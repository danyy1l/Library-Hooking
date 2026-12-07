// EXPECT: leaked_blocks=3 leaked_bytes=1792 double_free=0 invalid_free=0
#include "../types.h"
#include "test_common.h"
#include <stdlib.h>

static void leak_three_blocks(void) {
  // 1 KiB size memory allocation
  u32 *big = malloc(1 << 10);
  if (big == NULL) {
    FAIL("Couldn't allocate 1KiB!\n");
  }

  // 256B size memory allocation
  u32 *small = malloc(1 << 9);
  if (small == NULL) {
    FAIL("Couldn't allocate 256B!\n");
  }

  // 512B size memory allocation
  u32 *medium = malloc(1 << 8);
  if (medium == NULL) {
    FAIL("Couldn't allocate 512B!\n");
  }
}

int main(void) {
  WRITE_LIT(STDOUT_FILENO, "\n---- Test 2: Fixed size leaks. 1.75 KiB in 3 "
                           "blocks (1 KiB + 512B + 256B) ----\n\n");

  leak_three_blocks();

  return EXIT_SUCCESS;
}
