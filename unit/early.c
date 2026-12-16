/**
 * @file early.c
 * @brief Library that allocates in its constructor, before the detector's.
 *
 * Preloaded BEFORE the detector:
 * @code
 * LD_PRELOAD=./build/early.so:./build/dl_hook.so ./build/tests/test_fixed_leaks
 * @endcode
 * its constructor runs before detector_init(), so every malloc/free below
 * reaches the hooks before the real functions were resolved by the
 * constructor. Lazy resolution must handle them:
 *  - EARLY_ROUNDS small blocks allocated and freed: none may leak.
 *  - One block larger than the whole bootstrap buffer: with resolution
 *    only in the constructor, it would come from that buffer and fail.
 *  - One block of EARLY_LEAK bytes intentionally kept.
 *
 * Expected summary with test_fixed_leaks (3 blocks, 1792 bytes) plus the
 * kept block: leaked_blocks=4 leaked_bytes=1802.
 */

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define EARLY_ROUNDS 200
#define EARLY_SMALL 64
#define EARLY_BIG 4096 /* larger than the 1 KiB bootstrap buffer */
#define EARLY_LEAK 10

static void *kept; /* reachable from a global: still reported as a leak */

static void die(const char *msg) {
  write(STDERR_FILENO, msg, strlen(msg));
  _exit(1);
}

__attribute__((constructor)) static void early_init(void) {
  for (int i = 0; i < EARLY_ROUNDS; i++) {
    char *p = malloc(EARLY_SMALL);
    if (p == NULL) {
      die("early.so: small malloc failed\n");
    }
    memset(p, 0xAB, EARLY_SMALL);
    free(p);
  }

  char *big = malloc(EARLY_BIG);
  if (big == NULL) {
    die("early.so: big malloc failed (served from the bootstrap buffer?)\n");
  }
  memset(big, 0xCD, EARLY_BIG);
  free(big);

  kept = malloc(EARLY_LEAK);
  if (kept == NULL) {
    die("early.so: malloc failed\n");
  }
}
