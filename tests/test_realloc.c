// EXPECT: leaked_blocks=1 leaked_bytes=777 double_free=0 invalid_free=0
#include "../types.h"
#include "test_common.h"
#include <stdlib.h>
#include <unistd.h>

#define SMALL_BLOCK 16
#define BIG_BLOCK MiB(1)

/*        AUXILIARY          */

static void fill_pattern(u8 *p, size_t n) {
  if (p == NULL) {
    FAIL("Null pointer passed to fill\n");
  }

  for (size_t i = 0; i < n; i++) {
    p[i] = (u8)(i & 0xFF);
  }
}

static bool check_pattern(const u8 *p, size_t n) {
  if (p == NULL) {
    FAIL("Null pointer passed to check\n");
  }

  for (size_t i = 0; i < n; i++) {
    if (p[i] != (i & 0xFF)) {
      return false;
    }
  }

  return true;
}

/*******************************/

// Should behave just like malloc
static void realloc_null(void) {
  void *volatile null_var = NULL;

  // Compiler substitues this for malloc, so NULL is passed through volatile var
  u8 *p = realloc(null_var, SMALL_BLOCK);

  if (p == NULL) {
    FAIL("Memory was not reserved by realloc!\n");
  }

  fill_pattern(p, SMALL_BLOCK);

  if (!(check_pattern(p, SMALL_BLOCK))) {
    FAIL("Block is unusuable after realloc!\n");
  }

  free(p);
}

static void move_and_grow_block(void) {
  u8 *block = malloc(SMALL_BLOCK);
  if (block == NULL) {
    FAIL("Couldn't allocate memory!\n");
  }

  fill_pattern(block, SMALL_BLOCK);

  uintptr_t old_addr = (uintptr_t)block;
  u8 *p = realloc(block, BIG_BLOCK);

  if (p == NULL) {
    free(block);
    FAIL("Couldn't reallocate block!\n");
  }

  if ((uintptr_t)p != old_addr) {
    WRITE_LIT(STDOUT_FILENO, "Grow block: Block was moved!\n");
  } else {
    WRITE_LIT(STDOUT_FILENO, "Grow block: Block not moved!\n");
  }

  if (!(check_pattern(p, SMALL_BLOCK))) {
    free(p);
    FAIL("Pattern not conserved after grow!\n");
  }

  free(p);
}

static void shrink_block(void) {
  /* 1MiB allocation */
  u8 *block = malloc(BIG_BLOCK);

  if (block == NULL) {
    FAIL("Couldn't allocate block!\n");
  }

  fill_pattern(block, BIG_BLOCK);

  uintptr_t old_addr = (uintptr_t)block;
  u8 *p = realloc(block, SMALL_BLOCK);

  if (p == NULL) {
    free(block);
    FAIL("Couldn't reallocate block!\n");
  }

  if ((uintptr_t)p != old_addr) {
    WRITE_LIT(STDOUT_FILENO, "Shrink block: Block was moved!\n");
  } else {
    WRITE_LIT(STDOUT_FILENO, "Shrink block: Block not moved!\n");
  }

  if (!(check_pattern(p, SMALL_BLOCK))) {
    free(p);
    FAIL("Pattern not conserved after shrink!\n");
  }

  free(p);
}

static void impossible_size(void) {
  u8 *block = malloc(SMALL_BLOCK);

  if (block == NULL) {
    FAIL("Couldn't allocate block!\n");
  }

  fill_pattern(block, SMALL_BLOCK);

  volatile size_t size = SIZE_MAX / 2;

  u8 *p = realloc(block, size);

  if (p != NULL) {
    free(p);
    FAIL("Impossible size shouldn't be allocatable!\n");
  }

  if (!(check_pattern(block, SMALL_BLOCK))) {
    free(block);
    FAIL("Pattern not conserved after impossible size realloc!\n");
  }

  free(block);
}

static void intentional_leak(void) {
  u8 *block = malloc(SMALL_BLOCK);

  if (block == NULL) {
    FAIL("Couldn't allocate block!\n");
  }

  u8 *p = realloc(block, 777);

  if (p == NULL) {
    free(block);
    FAIL("Couldn't reallocate block!\n");
  }
  // Intentional leak
  // This way it is checked that block ptr is removed
  // and that new size is correctly saved (and lost) 777B.
}

int main(void) {
  WRITE_LIT(STDOUT_FILENO, "\n---- Test 6: Realloc ----\n\n");

  realloc_null();
  move_and_grow_block();
  shrink_block();
  impossible_size();
  intentional_leak();

  return EXIT_SUCCESS;
}
