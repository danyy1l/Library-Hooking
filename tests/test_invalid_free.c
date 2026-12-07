// EXPECT: leaked_blocks=0 leaked_bytes=0 double_free=0 invalid_free=4
#include "../types.h"
#include "test_common.h"

#define BLOCK_SIZE 64

static u32 global_array[4];

// Control case, freeing a NULL pointer
// shouldnt cause any errors
static void null_free(void) {
  void *volatile p = NULL;
  free(p);
}

// First case: address of a local variable
static void stack_free(void) {
  u32 var = 0xDEADBEEF;

  // Volatile pointer references the stack variable
  // this way, the compiler must read p from memory and is unaware that it
  // is in stack
  void *volatile p = &var;

  free(p);
}

// Second case: Freeing the inside of a valid block,
// misaligned (+4 B), glibc without a detector fails
static void misaligned_inside_block(void) {
  u8 *block = malloc(BLOCK_SIZE);

  if (block == NULL) {
    FAIL("Couldn't allocate block (misaligned)!\n");
  }

  // This shouldnt pass, fails alignment check (ptr-16) and aborts
  void *volatile p = block + 4;
  free(p);

  /* Real block gets correctly freed */
  free(block);
}

// Aligned to 16 bytes
// Glibc without detector will pass the alignment check and read block[0]
// as if it were a header.
static void aligned_inside_block(void) {
  u8 *block = malloc(BLOCK_SIZE);

  if (block == NULL) {
    FAIL("Couldn't allocate block (aligned)!\n");
  }

  // House of Spirit exploitation
  // https://heap-exploitation.dhavalkapil.com/attacks/house_of_spirit
  void *volatile p = (block + 0x10);
  free(p);

  free(block);
}

static void global_static_free(void) {
  void *volatile ptr = global_array;
  free(ptr);
}

int main(void) {
  WRITE_LIT(STDOUT_FILENO, "\n---- Test 4: Invalid frees ----\n\n");

  null_free();
  stack_free();
  misaligned_inside_block();
  aligned_inside_block();
  global_static_free();

  return EXIT_SUCCESS;
}
