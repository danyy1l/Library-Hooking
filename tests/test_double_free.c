// EXPECT: leaked_blocks=0 leaked_bytes=0 double_free=1 invalid_free=0
#include "../types.h"
#include "test_common.h"

int main(void) {
  WRITE_LIT(STDOUT_FILENO, "\n---- Test 3: Double free ----\n\n");

  u32 *ptr = malloc(KiB(1));
  if (ptr == NULL) {
    FAIL("Couldn't allocate 1KiB!\n");
  }

  free(ptr);
  free(ptr);

  return EXIT_SUCCESS;
}
