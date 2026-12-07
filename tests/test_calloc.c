// EXPECT: leaked_blocks=1 leaked_bytes=300 double_free=0 invalid_free=0
#include "../types.h"
#include "test_common.h"
#include <stdint.h>
#include <string.h>

#define DIRTY_BLOCKS 16 /* bigger than the 7 entries of glibc tcache */
#define DIRTY_ELEMS 256 /* 256 x u32 = 4096 B per block */
#define LEAK_N 3
#define LEAK_SIZE 100 /* 3 x 100 = 300 B, intentional leak */

/* Calloc over reused and dirty memory must zero it
 * Un bloque is not enough, as glibc stores recently freed blocks in tcache
 * and calloc does not check it. musl doesnt garantee reutilizing them
 * We dirty and free some blocks and allocate others with calloc:
 * some should fall over dirty memory
 */
static void check_zeroing_on_reused_memory(void) {
  u32 *dirty[DIRTY_BLOCKS];
  uintptr_t dirty_addr[DIRTY_BLOCKS];

  for (size_t b = 0; b < DIRTY_BLOCKS; b++) {
    dirty[b] = malloc(DIRTY_ELEMS * sizeof *dirty[b]);
    if (dirty[b] == NULL) {
      FAIL("Couldn't allocate dirty block!\n");
    }
    memset(dirty[b], 0xFF, DIRTY_ELEMS * sizeof *dirty[b]);
  }

  /* Guard block, prevents freed blocks to fuse with the top of the heap
   * and be lost as reusable blocks*/
  void *guard = malloc(16);
  if (guard == NULL) {
    FAIL("Couldn't allocate guard block!\n");
  }

  /* Store the addresses as ints before free
   * Using the value of a freed pointer is UB, unlike uintptr_t
   */
  for (size_t b = 0; b < DIRTY_BLOCKS; b++) {
    dirty_addr[b] = (uintptr_t)dirty[b];
    free(dirty[b]);
  }

  u32 *clean[DIRTY_BLOCKS];
  size_t reused = 0;
  for (size_t b = 0; b < DIRTY_BLOCKS; b++) {
    clean[b] = calloc(DIRTY_ELEMS, sizeof *clean[b]);
    if (clean[b] == NULL) {
      FAIL("Couldn't allocate clean block!\n");
    }
    for (size_t d = 0; d < DIRTY_BLOCKS; d++) {
      if ((uintptr_t)clean[b] == dirty_addr[d]) {
        reused++;
        break;
      }
    }

    /* iterate bytes with unsigned char, to check that everything is zeroed */
    const u8 *bytes = (const u8 *)clean[b];
    for (size_t i = 0; i < DIRTY_ELEMS * sizeof *clean[b]; i++) {
      if (bytes[i] != 0) {
        FAIL("Reused memory was not zeroed!\n");
      }
    }
  }

  if (reused > 0) {
    WRITE_LIT(STDOUT_FILENO, "calloc reused dirty memory (zeroing tested)\n");
  } else {
    WRITE_LIT(STDOUT_FILENO, "WARNING: calloc never reused dirty memory, "
                             "zeroing check is weaker\n");
  }

  for (size_t b = 0; b < DIRTY_BLOCKS; b++) {
    free(clean[b]);
  }
  free(guard);
}

/* n*size overflows size_t, expecting NULL return */
static void check_overflow(void) {
  volatile size_t n = SIZE_MAX / 2;
  volatile size_t size = 4;

  void *p = calloc(n, size);
  if (p != NULL) {
    free(p);
    FAIL("Overflowing calloc did not return NULL!\n");
  }
}

/* intentional leak */
static void leak_one_calloc(void) {
  char *p = calloc(LEAK_N, LEAK_SIZE);
  if (p == NULL) {
    FAIL("Couldn't allocate leaked block!\n");
  }
}

int main(void) {
  WRITE_LIT(STDOUT_FILENO, "\n---- Test 5: calloc (zeroing, overflow, size "
                           "recorded: 1 leak of 300 B) ----\n\n");

  check_zeroing_on_reused_memory();
  check_overflow();
  leak_one_calloc();

  return EXIT_SUCCESS;
}
