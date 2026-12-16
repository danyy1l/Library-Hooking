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
 */

#define _GNU_SOURCE
#include "fmt.h"
#include "table.h"
#include "types.h"
#include <dlfcn.h>
#include <errno.h>
#include <link.h>
#include <sched.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define BUF_SIZE KiB(1)

// Invalid free counters. Read by destructor
static _Atomic u64 double_free_count = 0;
static _Atomic u64 invalid_free_count = 0;

/********************** RECURSION GUARD *********************************/

// calloc internally calls malloc. without a guard, each calloc call gets
// stored twice in the register. MUST be thread local, in the contrary it would:
// malloc --> reads guard -> __tls_get_addr -> malloc -> reads guards --> ...
static __thread int in_hook __attribute__((tls_model("initial-exec")));

/********************** REAL POINTERS *********************************/

// As static limits scope to the module, its needed for malloc's address
// to be inaccessible from the outside (thus hooking is forced)
static void *(*p_malloc)(size_t);
static void *(*p_calloc)(size_t, size_t);
static void (*p_free)(void *);
static void *(*p_realloc)(void *, size_t);

enum { INIT_NONE = 0, INIT_RUNNING, INIT_DONE };
static _Atomic i32 init_state; /* INIT_NONE on startup */

/* Marks the thread it is resolving to recognize when dlsym
 * reentres a hook from the same thread
 */
static __thread i32 resolving __attribute__((tls_model("initial-exec")));

static void resolve(void) {
  if (init_state == INIT_DONE) {
    return;
  }

  i32 expected = INIT_NONE;
  if (atomic_compare_exchange_strong(&init_state, &expected, INIT_RUNNING)) {
    /* this thread won */
    resolving = 1;
    if (p_malloc == NULL)
      p_malloc = dlsym(RTLD_NEXT, "malloc");
    if (p_calloc == NULL)
      p_calloc = dlsym(RTLD_NEXT, "calloc");
    if (p_free == NULL)
      p_free = dlsym(RTLD_NEXT, "free");
    if (p_realloc == NULL)
      p_realloc = dlsym(RTLD_NEXT, "realloc");

    atomic_store(&init_state, INIT_DONE);
    resolving = 0;
    return;
  }

  if (resolving == 1) {
    /* if cant set state but this thread is the one resolving just return,
       the thread called from inside dlsym (return and use startup buffer)*/
    return;
  } else {
    /* another thread is resolving, wait until inti_state == INIT_DONE */
    while (init_state != INIT_DONE) {
      sched_yield();
    }
  }
}

/******************** DYNAMIC LINKER RANGE *****************************/

/**
 * When a pthread is created it needs its own copy of TLS vars of the program
 * glibc saves then in thread stack, reserved with mmap
 * Each thread also has a pointer table saying where its copy of each lib is
 * (DTV). DTV is reserved with CALLOC! so it gets registered by the hook
 *
 * but glibc doesnt free its stack and saves it in cache to reuse in next
 * pthread_create call
 *
 * The opted solution is finding these DTV and filtering them from the detector
 */

/* Address range [ld_start, ld_end) of dyamic linker ld-linux
 * Filled once by detector_init. Stays 0 on musl as it has no ld-linux
 */
static uintptr_t ld_start, ld_end;

/* dl_iterate_phdr callback -> records the PT_LOAD segments of ld-linux */
static int find_ld(struct dl_phdr_info *info, size_t size, void *data) {
  (void)size;
  (void)data;

  if (strstr(info->dlpi_name, "/ld-linux") == NULL) {
    return 0; /* not dynamic linker */
  }

  for (i32 i = 0; i < info->dlpi_phnum; i++) {
    const ElfW(Phdr) *ph = &info->dlpi_phdr[i];
    if (ph->p_type != PT_LOAD) {
      continue;
    }

    uintptr_t start = info->dlpi_addr + ph->p_vaddr;
    uintptr_t end = start + ph->p_memsz;
    if (ld_start == 0 || start < ld_start) {
      ld_start = start;
    }

    if (end > ld_end) {
      ld_end = end;
    }
  }

  return 1; /* found -> stop */
}

/* true if the hook was called from the dynamic linker (e.g. the TLS of a
 * new thread). Must be a macro: __builtin_return_address(0) refers to the
 * function it is written in, which has to be the hook itself */
#define FROM_LD()                                                              \
  ((uintptr_t)__builtin_return_address(0) >= ld_start &&                       \
   (uintptr_t)__builtin_return_address(0) < ld_end)

/********************** CONSTRUCTOR *********************************/

/**
 * @brief Initializes the detector when the library is loaded
 *
 * Resolves the real allocator functions with dlsym any
 * allocation dlsym makes meanwhile is served from the bootstrap buffer.
 * Then registers the fork handlers of the table, with the reentrancy guard
 * set so that pthread_atfork's own allocations are not tracked.
 */
__attribute__((constructor)) static void detector_init(void) {
  resolve();

  in_hook = 1;
  dl_iterate_phdr(find_ld, NULL);
  table_register_fork_handlers();
  in_hook = 0;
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

/********************** FUNCTION HOOKS *********************************/

void *malloc(size_t size) {
  if (init_state != INIT_DONE) {
    resolve();
    if (init_state != INIT_DONE) {
      return bootstrap_alloc(size); /* reentry from dlsym */
    }
  }

  if (in_hook) {
    return p_malloc(size);
  }

  in_hook = 1;

  void *p_return = p_malloc(size);
  if (p_return != NULL) {
    table_insert(p_return, size, FROM_LD());
  }

  // if p_return is NULL no need to handle error
  // as it is not the hooks responsability

  in_hook = 0;
  return p_return;
}

void *calloc(size_t n, size_t bytes) {
  if (init_state != INIT_DONE) {
    resolve();
    if (init_state != INIT_DONE) {
      /* re-entry from dlsym: serve from the bootstrap buffer */
      if (bytes != 0 && n > SIZE_MAX / bytes) {
        errno = ENOMEM; /* n * bytes overflows */
        return NULL;
      }
      return bootstrap_alloc(n * bytes);
    }
  }

  if (in_hook) {
    return p_calloc(n, bytes);
  }

  in_hook = 1;

  void *p_return = p_calloc(n, bytes);
  if (p_return != NULL) {
    table_insert(p_return, n * bytes, FROM_LD());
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

  if (init_state != INIT_DONE) {
    resolve();
    if (init_state != INIT_DONE) {
      return; /* re-entry from dlsym: p_free is not available yet */
    }
  }

  if (in_hook) {
    p_free(ptr);
    return;
  }

  in_hook = 1;

  Writer w;
  w_init(&w, STDERR_FILENO);

  switch (table_remove(ptr, NULL)) {
  case FREE_OK:
    p_free(ptr);
    break;
  case FREE_INVALID:
    atomic_fetch_add_explicit(&invalid_free_count, 1, memory_order_relaxed);
    w_str(&w, "Invalid free of: ");
    w_hex(&w, (u64)(uintptr_t)(ptr));
    w_str(&w, "\n");
    break;
  case FREE_DOUBLE:
    atomic_fetch_add_explicit(&double_free_count, 1, memory_order_relaxed);
    w_str(&w, "Double free of: ");
    w_hex(&w, (u64)(uintptr_t)(ptr));
    w_str(&w, "\n");
    break;
  }

  w_flush(&w);
  in_hook = 0;
}

void *realloc(void *ptr, size_t new_size) {
  if (init_state != INIT_DONE) {
    resolve();
    if (init_state != INIT_DONE) {
      /* re-entry from dlsym */
      if (ptr == NULL) {
        return bootstrap_alloc(new_size);
      }
      errno = ENOMEM;
      return NULL;
    }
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
      table_insert(new_ptr, new_size, FROM_LD());
    }
  } else {
    size_t old_size;
    FreeResult res = table_remove(ptr, &old_size);

    if (res == FREE_OK) {
      new_ptr = p_realloc(ptr, new_size);

      if (new_ptr != NULL) {
        table_insert(new_ptr, new_size, FROM_LD());
      } else if (new_size != 0) {
        /* failed, old entry still exists */
        table_insert(ptr, old_size, FROM_LD());
      }
    } else {

      Writer w;
      w_init(&w, STDERR_FILENO);

      switch (res) {
      case FREE_INVALID:
        atomic_fetch_add_explicit(&invalid_free_count, 1, memory_order_relaxed);
        w_str(&w, "Invalid free of: ");
        w_hex(&w, (u64)(uintptr_t)(ptr));
        w_str(&w, "\n");
        break;
      case FREE_DOUBLE:
        atomic_fetch_add_explicit(&double_free_count, 1, memory_order_relaxed);
        w_str(&w, "Double free of: ");
        w_hex(&w, (u64)(uintptr_t)(ptr));
        w_str(&w, "\n");
        break;
      default:
        break;
      }
      w_flush(&w);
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
