/**
 *  Hooking de Librerías (LD_PRELOAD): Crear una librería dinámica (.so) que
 * secuestre llamadas a malloc() y free() en programas ajenos compilados para
 * rastrear fugas de memoria en tiempo real.
 */

#include "types.h"
#include <dlfcn.h>
#include <stdlib.h>
#include <unistd.h>

// Como static limita el scope al modulo, lo necesito para que la direccion de
// malloc sea inaccesible desde fuera (asi fuerzo mi hooking)
static void *(*p_malloc)(const size_t);
static void *(*p_calloc)(const u64, const u64);
static void *(*p_free)(const void *);

/* Struct for memory tracking */
typedef struct {
  void *mem_ptr;
  size_t mem_size;
} AMem;

/* Array estatico global de 1024 posiciones */
static AMem mem_counter[KiB(1)];
static u64 i = 0;

__attribute__((constructor)) void init_pointers() {
  if (p_malloc == NULL)
    p_malloc = dlsym(RTLD_NEXT, "malloc");
  if (p_calloc == NULL)
    p_calloc = dlsym(RTLD_NEXT, "calloc");
  if (p_free == NULL)
    p_free = dlsym(RTLD_NEXT, "free");
}

void *malloc(size_t size) {
  void *p_return = p_malloc(size);
  if (i < 1024 && p_return != NULL) {
    mem_counter[i].mem_ptr = p_return;
    mem_counter[i].mem_size = size;
    ++i;
  } else
    // TODO: Handle better errors
    write(STDERR_FILENO, "ERROR\n", 6);

  return p_return;
}
