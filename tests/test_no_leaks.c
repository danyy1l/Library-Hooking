// EXPECT: leaked_blocks=0 leaked_bytes=0 double_free=0 invalid_free=0
#include "../types.h"
#include "test_common.h"
#include <errno.h>
#include <stdlib.h>

#define ROWS 4
#define COLS 50
#define MAX_KIB (MiB(4) / KiB(1))

int main(int argc, char *argv[]) {
  if (argc != 2) {
    FAIL("Usage: ./test_no_leaks <KiB to allocate>\n");
  }

  long kbytes = 0;
  errno = 0;
  char *endptr = NULL;
  kbytes = strtol(argv[1], &endptr, 10);
  if (endptr == argv[1]) {
    FAIL("ERROR: Input size must be an integer\n");
  } else if (*endptr != '\0') {
    FAIL("ERROR: Garbage data after number\n");
  } else if (errno == ERANGE || (unsigned long)kbytes - 1 >= MAX_KIB) {
    FAIL("ERROR: Number out of range (1-4096)\n");
  }

  WRITE_LIT(
      STDOUT_FILENO,
      "\n---- Test 1: 800B matrix and input size array. No leaks ----\n\n");

  // Small size memory allocation
  u32 **matrix = malloc(ROWS * sizeof(*matrix));
  if (matrix == NULL) {
    FAIL("Couldn't allocate memory!\n");
  }

  // Fragmented on purpose
  for (u32 i = 0; i < ROWS; i++) {
    matrix[i] = malloc(COLS * sizeof(*matrix[i]));
    if (matrix[i] == NULL) {
      for (u32 j = 0; j < i; j++) {
        free(matrix[j]);
      }
      free(matrix);
      FAIL("Couldn't allocate memory for matrix rows\n");
    }
  }

  // Fill array
  u32 count = 0;
  for (u32 i = 0; i < ROWS; i++) {
    for (u32 j = 0; j < COLS; j++) {
      matrix[i][j] = count;
      count++;
    }
  }

  for (u32 i = 0; i < ROWS; i++) {
    free(matrix[i]);
  }
  free(matrix);

  WRITE_LIT(STDOUT_FILENO, "Successfully freed matrix\n");

  u32 *big_malloc = malloc(KiB(kbytes));
  if (big_malloc == NULL) {
    FAIL("Couldn't allocate memory for big matrix\n");
  }

  free(big_malloc);

  return EXIT_SUCCESS;
}
