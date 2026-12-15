/**
 * @file dl_hook.c
 * @brief Heap error detector loaded with LD_PRELOAD
 *
 * Interposes malloc, calloc, realloc and free in any dynamically linked
 * program. Every allocation is recorded in a table (see table.h); when the
 * program exits, a destructor reports the blocks that were never freed
 *
 * Errors detected:
 *  - Memory leaks: blocks still live at exit.
 *  - Double frees: free/realloc of a block that was already freed.
 *  - Invalid frees: free/realloc of a pointer that was never allocated
 *
 * Invalid and double frees are reported on stderr and are never passed to
 * the libc, which would abort or corrupt the heap
 *
 * Internals:
 *  - The real functions are resolved with dlsym(RTLD_NEXT, ...). While they
 *    are being resolved, allocations are served from a static bootstrap
 *    buffer
 *  - A per-thread reentrancy guard lets calls made from inside a hook (for
 *    example, musl's calloc calling malloc) go straight to the libc without
 *    being tracked.
 *  - Output uses write(2) through fmt.h, never stdio
 *
 * The report ends with a fixed-format line read by scripts/run_tests.sh:
 * @code
 * LEAK SUMMARY: leaked_blocks=N leaked_bytes=N double_free=N invalid_free=N
 * @endcode
 *
 * Usage:
 * @code
 * LD_PRELOAD=./build/dl_hook.so ./program
 * @endcode
 *
 * @note Not thread-safe yet: the table is not protected by a lock
 */

#define _GNU_SOURCE
#include "fmt.h"
#include "table.h"
#include "types.h"
#include <dlfcn.h>
#include <errno.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define BUF_SIZE KiB(1)
#define TABLE_SIZE KiB(4)

// Invalid free counters. Read by destructor
static u64 double_free_count = 0;
static u64 invalid_free_count = 0;

/********************** REAL POINTERS *********************************/

// As static limits scope to the module, its needed for malloc's address
// to be inaccessible from the outside (thus hooking is forced)
static void *(*p_malloc)(const size_t);
static void *(*p_calloc)(const size_t, const size_t);
static void (*p_free)(void *);
static void *(*p_realloc)(const void *, const size_t);

__attribute__((constructor)) static void init_pointers(void) {
  if (p_malloc == NULL)
    p_malloc = dlsym(RTLD_NEXT, "malloc");
  if (p_calloc == NULL)
    p_calloc = dlsym(RTLD_NEXT, "calloc");
  if (p_free == NULL)
    p_free = dlsym(RTLD_NEXT, "free");
  if (p_realloc == NULL)
    p_realloc = dlsym(RTLD_NEXT, "realloc");
}

/********************** STARTUP BUFFER *********************************/

#define BOOTSTRAP_ALIGN _Alignof(max_align_t)
#define ALIGN_UP(x, a) (((x) + ((a) - 1)) & ~(size_t)((a) - 1))

/* As dlsym uses malloc internally, a small amount of static RAM is declared for
 * it to ignore malloc */
static _Alignas(max_align_t) char buffer[BUF_SIZE];
static size_t offset = 0;

static void *bootstrap_alloc(size_t size) {
  size_t start = ALIGN_UP(offset, BOOTSTRAP_ALIGN);

  if (start > sizeof(buffer) || size > sizeof(buffer) - start) {
    errno = ENOMEM;
    return NULL;
  }

  offset = start + size;
  return buffer + start;
}

/********************** RECURSION GUARD *********************************/

// calloc internally calls malloc. without a guard, each calloc call gets
// stored twice in the register. MUST be thread local, in the contrary it would:
// malloc --> reads guard -> __tls_get_addr -> malloc -> reads guards --> ...
static __thread int in_hook __attribute__((tls_model("initial-exec")));

/********************** FUNCTION HOOKS *********************************/

void *malloc(size_t size) {
  /* dlsym patch: if p_malloc = NULL, it means dlsym is trying to allocate mem,
   * we point it to the static memory and return */
  if (p_malloc == NULL) {
    return bootstrap_alloc(size);
  }

  if (in_hook) {
    return p_malloc(size);
  }

  in_hook = 1;

  void *p_return = p_malloc(size);
  if (p_return != NULL) {
    table_insert(p_return, size);
  }

  // if p_return is NULL no need to handle error
  // as it is not the hooks responsability

  in_hook = 0;
  return p_return;
}

void *calloc(size_t n, size_t bytes) {
  /* dlsym patch: if p_calloc = NULL, it means dlsym is trying to allocate mem,
   * we point it to the static memory and return */
  if (p_calloc == NULL) {
    if (bytes != 0 && n > SIZE_MAX / bytes) {
      errno = ENOMEM; // n * bytes overflows
      return NULL;
    }

    return bootstrap_alloc(n * bytes);
  }

  if (in_hook) {
    return p_calloc(n, bytes);
  }

  in_hook = 1;

  void *p_return = p_calloc(n, bytes);
  if (p_return != NULL) {
    table_insert(p_return, n * bytes);
  }

  in_hook = 0;
  return p_return;
}

void free(void *ptr) {
  if (ptr == NULL)
    return;

  /* dlsym patch: if the ptr belongs to the static memory, we do nothing */
  if (ptr >= (void *)buffer && ptr < (void *)(buffer + sizeof(buffer)))
    return;

  if (in_hook) {
    p_free(ptr);
    return;
  }

  in_hook = 1;

  HashEntry *e = table_find(ptr);

  Writer w;
  w_init(&w, STDERR_FILENO);
  if (e == NULL) {
    /* invalid free */
    ++invalid_free_count;
    w_str(&w, "Invalid free of: ");
    w_hex(&w, (u64)(uintptr_t)(ptr));
    w_str(&w, "\n");
  } else if (e->state == BLOCK_FREED) {
    ++double_free_count;
    w_str(&w, "Double free of: ");
    w_hex(&w, (u64)(uintptr_t)(e->key_ptr));
    w_str(&w, "\n");
  } else {
    table_mark_free(e);
    p_free(ptr);
  }

  w_flush(&w);
  in_hook = 0;
}

void *realloc(void *ptr, size_t new_size) {
  if (p_realloc == NULL) {
    if (ptr == NULL) {
      return bootstrap_alloc(new_size);
    }
    errno = ENOMEM;
    return NULL;
  }

  /* block is in startup buffer -> move to libc block */
  char *buf_end = buffer + sizeof(buffer);
  if ((char *)ptr >= buffer && (char *)ptr < buf_end) {
    void *new_ptr = malloc(new_size); /* my hook -> gets registered */
    if (new_ptr == NULL) {
      return NULL;
    }

    /* Old block size is unknown -> copy the requested mem, without
     * exceeding buf end */
    size_t available = (size_t)(buf_end - (char *)ptr);
    memcpy(new_ptr, ptr, new_size < available ? new_size : available);

    return new_ptr;
  }

  if (in_hook) {
    return p_realloc(ptr, new_size);
  }

  in_hook = 1;

  void *new_ptr = NULL;

  if (ptr == NULL) {
    new_ptr = p_realloc(NULL, new_size);
    if (new_ptr != NULL) {
      table_insert(new_ptr, new_size);
    }
  } else {
    HashEntry *e = table_find(ptr);

    if (e == NULL || e->state == BLOCK_FREED) {
      /* Inform */
      Writer w;
      w_init(&w, STDERR_FILENO);
      if (e == NULL) {
        ++invalid_free_count;
        w_str(&w, "Invalid free of: ");
        w_hex(&w, (u64)(uintptr_t)(ptr));
        w_str(&w, "\n");
      } else {
        ++double_free_count;
        w_str(&w, "Double free of: ");
        w_hex(&w, (u64)(uintptr_t)(e->key_ptr));
        w_str(&w, "\n");
      }
      w_flush(&w);
    } else {
      new_ptr = p_realloc(ptr, new_size);
      if (new_ptr != NULL) {
        // NOTE: Order matters, table_insert could rehash and invalidate e
        table_mark_free(e);
        table_insert(new_ptr, new_size);
      } else {
        /* realloc(ptr, 0) frees the block */
        if (new_size == 0) {
          table_mark_free(e);
        }
      }
    }
  }

  in_hook = 0;
  return new_ptr;
}

/********************** DESTRUCTOR & REPORT *********************************/

__attribute__((destructor)) static void exit_program(void) {
  Writer w;
  w_init(&w, STDERR_FILENO);

  u64 leaked_blocks = 0;
  u64 leaked_bytes = 0;

  // LEAK SUMMARY: leaked_blocks=0 leaked_bytes=0 double_free=0 invalid_free=0
  table_leaks(&leaked_blocks, &leaked_bytes);

  w_str(&w, "LEAK SUMMARY: leaked_blocks=");
  w_dec(&w, leaked_blocks);
  w_str(&w, " leaked_bytes=");
  w_dec(&w, leaked_bytes);
  w_str(&w, " double_free=");
  w_dec(&w, double_free_count);
  w_str(&w, " invalid_free=");
  w_dec(&w, invalid_free_count);
  w_str(&w, "\n");

  if (leaked_blocks == 0 && double_free_count == 0 && invalid_free_count == 0) {
    w_str(&w, "No leaks detected :)\n");
  }

  w_flush(&w);
}

/**********************************************************************/
