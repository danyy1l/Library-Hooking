/**
 *  Hooking de Librerías (LD_PRELOAD): Crear una librería dinámica (.so) que
 * secuestre llamadas a malloc() y free() en programas ajenos compilados para
 * rastrear fugas de memoria en tiempo real.
 */

#define _GNU_SOURCE
#include "types.h"
#include <dlfcn.h>
#include <stdlib.h>
#include <unistd.h>

// Como static limita el scope al modulo, lo necesito para que la direccion de
// malloc sea inaccesible desde fuera (asi fuerzo mi hooking)
static void *(*p_malloc)(const size_t);
static void *(*p_calloc)(const u64, const u64);
static void *(*p_free)(const void *);

// TODO: Improve this tracking strategy

/* Struct for memory tracking */
typedef struct {
  void *mem_ptr;
  size_t mem_size;
} AMem;
/* Array estatico global de 4096 posiciones */
static AMem mem_counter[KiB(4)];

/* As dlsym uses malloc internally, a small amount of static RAM is declared for
 * it to ignore malloc */

static char buffer[KiB(1)];
static size_t offset = 0;

__attribute__((constructor)) static void init_pointers() {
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
    void *temp = buffer + offset;
    offset += size;
    return temp;
  }
  void *p_return = p_malloc(size);
  if (p_return != NULL) {
    for (u64 i = 0; i < KiB(4); i++) {
      if (mem_counter[i].mem_ptr == NULL) {
        mem_counter[i].mem_ptr = p_return;
        mem_counter[i].mem_size = size;
        break;
      }
    }
  } else
    // TODO: Handle better errors
    write(STDERR_FILENO, "ERROR\n", 6);

  return p_return;
}

void *calloc(u64 n, u64 bytes) {
  /* dlsym patch: if p_calloc = NULL, it means dlsym is trying to allocate mem,
   * we point it to the static memory and return */
  if (p_calloc == NULL) {
    void *temp = buffer + offset;
    offset += (n * bytes);
    return temp;
  }

  void *p_return = p_calloc(n, bytes);
  if (p_return != NULL) {
    for (u64 i = 0; i < KiB(4); i++) {
      if (mem_counter[i].mem_ptr == NULL) {
        mem_counter[i].mem_ptr = p_return;
        mem_counter[i].mem_size = n * bytes;
        break;
      }
    }
  } else
    // TODO: Handle better errors
    write(STDERR_FILENO, "ERROR\n", 6);

  return p_return;
}

void free(void *ptr) {
  _Bool freed = 0;

  if (ptr == NULL)
    return;

  /* dlsym patch: if the ptr belongs to the static memory, we do nothing */
  if (ptr >= (void *)buffer && ptr < (void *)(buffer + sizeof(buffer)))
    return;

  for (size_t i = 0; i < KiB(4); i++) {
    if (mem_counter[i].mem_ptr == ptr) {
      mem_counter[i].mem_ptr = NULL;
      freed = 1;
      break;
    }
  }

  if (freed == 0) {
    char str[] = "ERR: No such pointer!\n";
    write(STDERR_FILENO, str, sizeof(str) - 1);
  }
  p_free(ptr);
}

__attribute__((destructor)) static void exit_program() {
  for (size_t i = 0; i < KiB(4); i++) {
    if (mem_counter[i].mem_ptr != NULL) {
    }
  }
}
