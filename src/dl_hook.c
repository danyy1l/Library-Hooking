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
#include <unistd.h>

/**********************************************************************/

#define BOOTSTRAP_ALIGN _Alignof(max_align_t)
#define ALIGN_UP(x, a) (((x) + ((a) - 1)) & ~(size_t)((a) - 1))

/* As dlsym uses malloc internally, a small amount of static RAM is declared for
 * it to ignore malloc */
static _Alignas(max_align_t) char buffer[KiB(1)];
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

/************************************************************************/

// Como static limita el scope al modulo, lo necesito para que la direccion de
// malloc sea inaccesible desde fuera (asi fuerzo mi hooking)
static void *(*p_malloc)(const size_t);
static void *(*p_calloc)(const size_t, const size_t);
static void *(*p_free)(void *);

// TODO: Improve this tracking strategy

/* Struct for memory tracking */
typedef struct {
  void *mem_ptr;
  size_t mem_size;
} MemBlock;

/* Static global array of 4096 positions */
static MemBlock mem_blocks[KiB(4)];

// RECURSION GUARD
// calloc internally calls malloc. without a guard, each calloc call gets
// stored twice in the register. MUST be thread local, in the contrary it would
// malloc --> reads guard -> __tls_get_addr -> malloc -> reads guards
static __thread int in_hook __attribute__((tls_model("initial-exec")));

/************************************************************************/

__attribute__((constructor)) static void init_pointers(void) {
  if (p_malloc == NULL)
    p_malloc = dlsym(RTLD_NEXT, "malloc");
  if (p_calloc == NULL)
    p_calloc = dlsym(RTLD_NEXT, "calloc");
  if (p_free == NULL)
    p_free = dlsym(RTLD_NEXT, "free");
}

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
    for (u64 i = 0; i < KiB(4); i++) {
      if (mem_blocks[i].mem_ptr == NULL) {
        mem_blocks[i].mem_ptr = p_return;
        mem_blocks[i].mem_size = size;
        break;
      }
    }
  } else
    // TODO: Handle better errors
    write(STDERR_FILENO, "ERROR\n", 6);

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
    for (u64 i = 0; i < KiB(4); i++) {
      if (mem_blocks[i].mem_ptr == NULL) {
        mem_blocks[i].mem_ptr = p_return;
        mem_blocks[i].mem_size = n * bytes;
        break;
      }
    }
  } else
    // TODO: Handle better errors
    write(STDERR_FILENO, "ERROR\n", 6);

  in_hook = 0;
  return p_return;
}

void free(void *ptr) {
  _Bool freed = 0;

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

  for (size_t i = 0; i < KiB(4); i++) {
    if (mem_blocks[i].mem_ptr == ptr) {
      mem_blocks[i].mem_ptr = NULL;
      freed = 1;
      break;
    }
  }

  if (freed == 0) {
    char str[] = "ERR: No such pointer!\n";
    write(STDERR_FILENO, str, sizeof(str) - 1);
  }
  p_free(ptr);

  in_hook = 0;
}

__attribute__((destructor)) static void exit_program(void) {
  Writer w;
  w_init(&w, STDERR_FILENO);

  u64 leaked_blocks = 0;
  u64 leaked_bytes = 0;
  u64 double_free = 0;
  u64 invalid_free = 0;

  // LEAK SUMMARY: leaked_blocks=0 leaked_bytes=0 double_free=0 invalid_free=0
  for (size_t i = 0; i < KiB(4); i++) {
    if (mem_blocks[i].mem_ptr != NULL) {
      ++leaked_blocks;
      leaked_bytes += mem_blocks[i].mem_size;
    }
  }

  w_str(&w, "LEAK SUMMARY: leaked_blocks=");
  w_dec(&w, leaked_blocks);
  w_str(&w, " leaked_bytes=");
  w_dec(&w, leaked_bytes);
  w_str(&w, " double_free=");
  w_dec(&w, double_free);
  w_str(&w, " invalid_free=");
  w_dec(&w, invalid_free);
  w_str(&w, "\n");

  if (leaked_blocks == 0 && double_free == 0 && invalid_free == 0) {
    w_str(&w, "No leaks detected :)\n");
  }

  w_flush(&w);
}
