// EXPECT: leaked_blocks=0 leaked_bytes=0 double_free=0 invalid_free=0
#include "../types.h"
#include "test_common.h"
#include <pthread.h>

/*
 * N_THREADS threads start at the same time with a barrier and repeat:
 * 1. Allocate BLOCK_PER_ITER (using malloc and calloc)
 * 2. realloc from half to a larger size
 * 3. write and check on each block a thread-associated byte
 * 4. free them in a different order from allocation
 */

#define N_THREADS 8
#define ITERATIONS 20000
#define BLOCKS_PER_ITER 16

typedef struct {
  u32 id;
  pthread_barrier_t *start;
} ThreadArgs;

/* Variable but deterministic size */
static size_t block_size(u32 id, u32 iter, u32 k) {
  return 16 + ((id * 31u + iter * 7u + k * 13u) % 240u);
}

static bool fill_and_check(u8 *p, size_t n, u8 tag) {
  for (size_t i = 0; i < n; i++) {
    p[i] = tag;
  }
  for (size_t i = 0; i < n; i++) {
    if (p[i] != tag) {
      return false;
    }
  }
  return true;
}

/* Returns NULL if alright o an error msg */
static void *worker(void *arg) {
  ThreadArgs *a = arg;
  u8 tag = (u8)(a->id + 1); /* diff byte for each thread */
  u8 *blocks[BLOCKS_PER_ITER];
  size_t sizes[BLOCKS_PER_ITER];

  pthread_barrier_wait(a->start);

  for (u32 iter = 0; iter < ITERATIONS; iter++) {
    /* malloc for even, calloc uneven */
    for (u32 k = 0; k < BLOCKS_PER_ITER; k++) {
      sizes[k] = block_size(a->id, iter, k);
      blocks[k] = (k % 2 == 0) ? malloc(sizes[k]) : calloc(1, sizes[k]);
      if (blocks[k] == NULL) {
        return "malloc/calloc returned NULL";
      }
    }

    /* realloc half to a larger size */
    for (u32 k = 0; k < BLOCKS_PER_ITER; k += 2) {
      u8 *p = realloc(blocks[k], sizes[k] * 2);
      if (p == NULL) {
        return "realloc returned NULL";
      }
      blocks[k] = p;
      sizes[k] *= 2;
    }

    /* if two threads got same block, tag would be overwritten */
    for (u32 k = 0; k < BLOCKS_PER_ITER; k++) {
      if (!fill_and_check(blocks[k], sizes[k], tag)) {
        return "block content corrupted (shared between threads?)";
      }
    }

    /* 4. Liberar en orden distinto: primero impares hacia atras, luego pares */
    /* Free in diff order, first uneven  */
    for (u32 k = BLOCKS_PER_ITER - 1; k < BLOCKS_PER_ITER; k -= 2) {
      free(blocks[k]);
    }
    for (u32 k = 0; k < BLOCKS_PER_ITER; k += 2) {
      free(blocks[k]);
    }
  }

  return NULL;
}

int main(void) {
  WRITE_LIT(STDOUT_FILENO, "\n---- Test 7: Concurrency ----\n\n");

  pthread_t threads[N_THREADS];
  ThreadArgs args[N_THREADS];
  pthread_barrier_t start;

  if (pthread_barrier_init(&start, NULL, N_THREADS) != 0) {
    FAIL("pthread_barrier_init failed\n");
  }

  for (u32 i = 0; i < N_THREADS; i++) {
    args[i].id = i;
    args[i].start = &start;
    if (pthread_create(&threads[i], NULL, worker, &args[i]) != 0) {
      FAIL("pthread_create failed\n");
    }
  }

  bool ok = true;
  for (u32 i = 0; i < N_THREADS; i++) {
    void *ret;
    if (pthread_join(threads[i], &ret) != 0) {
      FAIL("pthread_join failed\n");
    }
    if (ret != NULL) {
      WRITE_LIT(STDOUT_FILENO, "worker error: ");
      write(STDOUT_FILENO, ret, strlen(ret));
      WRITE_LIT(STDOUT_FILENO, "\n");
      ok = false;
    }
  }

  pthread_barrier_destroy(&start);

  if (!ok) {
    FAIL("At least one worker failed\n");
  }

  WRITE_LIT(STDOUT_FILENO, "All workers finished correctly\n");
  return EXIT_SUCCESS;
}
