/**
 *  Hooking de Librerías (LD_PRELOAD): Crear una librería dinámica (.so) que
 * secuestre llamadas a malloc() y free() en programas ajenos compilados para
 * rastrear fugas de memoria en tiempo real.
 */

#define _GNU_SOURCE
#include "fmt.h"
#include "types.h"
#include <dlfcn.h>
#include <errno.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define BUF_SIZE KiB(1)
#define TABLE_SIZE KiB(4)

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

/********************** BLOCK TRACKING *********************************/

/* Enum to determine block state. Freed, live and empty blocks are
 * differentiated */
typedef enum { BLOCK_EMPTY = 0, BLOCK_LIVE, BLOCK_FREED } BlockState;

/* Struct for memory tracking */
typedef struct {
  void *mem_ptr;
  size_t mem_size;
  BlockState state;
} MemBlock;

/* Static global array of 4096 positions */
static MemBlock mem_blocks[TABLE_SIZE];

// Invalid free counters. Read by destructor
static u64 double_free_count = 0;
static u64 invalid_free_count = 0;

static void block_insert(void *ptr, size_t size) {
  MemBlock *empty = NULL;
  MemBlock *freed = NULL;

  for (size_t i = 0; i < TABLE_SIZE; i++) {
    MemBlock *b = &mem_blocks[i];

    if (b->state != BLOCK_EMPTY && b->mem_ptr == ptr) {
      /* libc reused freed address we can reactivate */
      b->state = BLOCK_LIVE;
      b->mem_size = size;
      return;
    }

    if (b->state == BLOCK_EMPTY && empty == NULL) {
      empty = b;
    } else if (b->state == BLOCK_FREED && freed == NULL) {
      freed = b;
    }
  }

  MemBlock *slot = (empty != NULL) ? empty : freed;
  if (slot == NULL) {
    return; /* array is full */
  }

  slot->mem_ptr = ptr;
  slot->mem_size = size;
  slot->state = BLOCK_LIVE;
}

static MemBlock *block_find(void *ptr) {
  for (size_t i = 0; i < TABLE_SIZE; i++) {
    if (mem_blocks[i].state != BLOCK_EMPTY && mem_blocks[i].mem_ptr == ptr) {
      return &mem_blocks[i];
    }
  }
  return NULL;
}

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
    block_insert(p_return, size);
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
    block_insert(p_return, n * bytes);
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

  MemBlock *b = NULL;
  for (size_t i = 0; i < TABLE_SIZE; i++) {
    if (mem_blocks[i].state != BLOCK_EMPTY && mem_blocks[i].mem_ptr == ptr) {
      b = &mem_blocks[i];
      break;
    }
  }

  Writer w;
  w_init(&w, STDERR_FILENO);
  if (b == NULL) {
    /* invalid free */
    ++invalid_free_count;
    w_str(&w, "Invalid free of: ");
    w_hex(&w, (u64)(uintptr_t)(ptr));
    w_str(&w, "\n");
  } else if (b->state == BLOCK_FREED) {
    ++double_free_count;
    w_str(&w, "Double free of: ");
    w_hex(&w, (u64)(uintptr_t)(b->mem_ptr));
    w_str(&w, "\n");
  } else {
    b->state = BLOCK_FREED;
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
      block_insert(new_ptr, new_size);
    }
  } else {
    MemBlock *b = block_find(ptr);

    if (b == NULL || b->state == BLOCK_FREED) {
      /* Inform */
      Writer w;
      w_init(&w, STDERR_FILENO);
      if (b == NULL) {
        ++invalid_free_count;
        w_str(&w, "Invalid free of: ");
        w_hex(&w, (u64)(uintptr_t)(ptr));
        w_str(&w, "\n");
      } else {
        ++double_free_count;
        w_str(&w, "Double free of: ");
        w_hex(&w, (u64)(uintptr_t)(b->mem_ptr));
        w_str(&w, "\n");
      }
      w_flush(&w);
    } else {
      new_ptr = p_realloc(ptr, new_size);
      if (new_ptr != NULL) {
        b->state = BLOCK_FREED;
        block_insert(new_ptr, new_size);
      } else {
        /* realloc(ptr, 0) frees the block */
        if (new_size == 0) {
          b->state = BLOCK_FREED;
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
  for (size_t i = 0; i < TABLE_SIZE; i++) {
    if (mem_blocks[i].state == BLOCK_LIVE) {
      ++leaked_blocks;
      leaked_bytes += mem_blocks[i].mem_size;
    }
  }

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
