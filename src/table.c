#include "table.h"
#include "types.h"
#include <pthread.h>
#include <stddef.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/types.h>
#include <unistd.h>

/* Conditional define for testing, usually it would make more sense to just
 * define it as pow of 2; but I prefer to test different tables:
 * -DTABLE_INIT_CAP=8 */
#ifndef TABLE_INIT_CAP
#define TABLE_INIT_CAP 1024
#endif

_Static_assert(TABLE_INIT_CAP >= 2 &&
                   (TABLE_INIT_CAP & (TABLE_INIT_CAP - 1)) == 0,
               "TABLE_INIT_CAP must be a power of 2(>=2)");

typedef struct {
  HashEntry *entries;   /**< Slot array, allocated with mmap */
  size_t capacity;      /**< Number of slots (power of 2) */
  size_t live;          /**< Slots in BLOCK_LIVE state */
  size_t tombstones;    /**< Slots in BLOCK_FREED state */
  u32 shift;            /**< 64 - log2(capacity), selects top bits of hash */
  pthread_mutex_t lock; /**< MutEx, prevents race conditions */
} HashTable;

/* Static storage starts zeroed
 * lock MUST be initialized statically bc hooks can exec BEFORE constructor
 * if pthread_mutex_init was used, first malloc's would acces
 * unprotected hashtable because mutex wouldnt be initialized
 */
static HashTable mem_table = {.lock = PTHREAD_MUTEX_INITIALIZER};

/* Standard Fibonacci hashing, constant is 2^64 / phi */
static size_t hash_ptr(void *ptr, u32 shift) {
  uintptr_t k = (uintptr_t)ptr;
  return (size_t)((k * 0x9e3779b97f4a7c15ULL) >> shift);
}

/**
 * Registered by table_register_fork_handlers().
 *  - fork_prepare: runs in the parent right before fork(). Takes the lock,
 *    waiting for any thread in the middle of a table operation
 *  - fork_parent: runs in the parent after fork(). Releases the lock
 *  - fork_child: runs in the child after fork(). Re-initializes the lock
 *    instead of unlocking it: the child's only thread is not the one that
 *    took it, and POSIX does not guarantee that unlocking is valid then
 */
static void fork_prepare(void) { pthread_mutex_lock(&mem_table.lock); }
static void fork_parent(void) { pthread_mutex_unlock(&mem_table.lock); }
static void fork_child(void) { pthread_mutex_init(&mem_table.lock, NULL); }

HIDDEN void table_register_fork_handlers(void) {
  pthread_atfork(fork_prepare, fork_parent, fork_child);
}

/**
 * @brief Moves the table to a new slot array of @p new_cap slots
 *
 * Covers three cases:
 *  - Creation: if the table has no array it just allocates one
 *  - Growth: called with a larger capacity
 *  - Cleanup: called with the same capacity to drop the tombstones
 *
 * Only BLOCK_LIVE entries are moved tombstones are discarded, so a double
 * free of a block freed before the resize is later reported as an invalid
 * free. On success the old array is released with munmap
 *
 * @param new_cap New number of slots. Must be a power of 2
 * @return true on success; false if mmap failed, in which case the table is
 *         left unchanged
 */
static bool table_resize(size_t new_cap) {
  if (new_cap <= mem_table.live) {
    return false; /* live entries will not fit */
  }

  HashEntry *new_entries =
      mmap(NULL, sizeof(HashEntry) * new_cap, PROT_READ | PROT_WRITE,
           MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);

  if (new_entries == MAP_FAILED) {
    return false;
  }

  /* table_resize does not take mutex
   * This function is called by the rest of the implementation,
   * so it is its caller's need to lock it
   */

  u32 shift = 64 - __builtin_ctzll(new_cap);
  if (mem_table.entries != NULL) {
    for (size_t i = 0; i < mem_table.capacity; i++) {
      HashEntry current = mem_table.entries[i];
      if (current.state == BLOCK_LIVE) {
        size_t j = hash_ptr(current.key_ptr, shift);

        while (new_entries[j].state != BLOCK_EMPTY) {
          j = (j + 1) & (new_cap - 1);
        }

        new_entries[j] = current;
      }
    }

    munmap(mem_table.entries, sizeof(HashEntry) * mem_table.capacity);
  }

  mem_table.entries = new_entries;
  mem_table.shift = shift;
  mem_table.capacity = new_cap;
  mem_table.tombstones = 0;

  return true;
}

static HashEntry *lookup(void *ptr) {
  if (mem_table.entries == NULL)
    return NULL;

  size_t idx = hash_ptr(ptr, mem_table.shift);
  for (size_t i = 0; i < mem_table.capacity; i++) {
    HashEntry *target = mem_table.entries + idx;

    if (target->state == BLOCK_EMPTY) {
      return NULL;
    }

    if (target->key_ptr == ptr) {
      return target;
    }

    idx = (idx + 1) & (mem_table.capacity - 1);
  }

  return NULL;
}

HIDDEN void table_insert(void *ptr, size_t size, bool internal) {
  pthread_mutex_lock(&mem_table.lock);

  if (mem_table.entries == NULL) {
    if (!table_resize(TABLE_INIT_CAP)) {
      static const char msg[] = "ERROR: cannot create table. Aborting...\n";
      pthread_mutex_unlock(&mem_table.lock);
      write(STDERR_FILENO, msg, sizeof(msg) - 1);
      abort();
    }
    /* Avoid filling the table over 50% so linear probing doesnt end up O(n) */
  } else if ((mem_table.live + mem_table.tombstones + 1) * 2 >
             mem_table.capacity) {
    /* If most entries are tombstones, just empty them, otherwise, duplicate */
    size_t new_cap = mem_table.capacity;
    if (!(mem_table.live * 4 < mem_table.capacity)) {
      new_cap *= 2;
    }

    if (!table_resize(new_cap) &&
        (mem_table.live + mem_table.tombstones == mem_table.capacity)) {
      static const char msg[] = "ERROR: cannot grow table. Aborting...\n";
      pthread_mutex_unlock(&mem_table.lock);
      write(STDERR_FILENO, msg, sizeof(msg) - 1);
      abort();
    }
  }

  HashEntry *empty = NULL;
  HashEntry *tomb = NULL;

  size_t idx = hash_ptr(ptr, mem_table.shift);
  for (size_t i = 0; i < mem_table.capacity; i++) {
    HashEntry *target = mem_table.entries + idx;

    if (target->state == BLOCK_EMPTY) {
      empty = target;
      break;
    }

    if (target->key_ptr == ptr) {
      if (target->state == BLOCK_FREED) {
        mem_table.tombstones--;
        mem_table.live++;
      }

      target->state = BLOCK_LIVE;
      target->mem_size = size;
      pthread_mutex_unlock(&mem_table.lock);
      return;
    }

    if (target->state == BLOCK_FREED && tomb == NULL) {
      tomb = target;
    }

    idx = (idx + 1) & (mem_table.capacity - 1);
  }

  HashEntry *dest = (tomb != NULL) ? tomb : empty;
  if (dest == NULL) {
    /* This line is actually unreachable because if full, it would have aborted
     * earlier. Remains as a guard in case code changes in the future*/
    static const char msg[] =
        "ERROR: table is full and cannot grow. Aborting...\n";
    write(STDERR_FILENO, msg, sizeof(msg) - 1);
    pthread_mutex_unlock(&mem_table.lock);
    abort();
  }

  if (dest == tomb) {
    mem_table.tombstones--;
  }
  mem_table.live++;

  dest->key_ptr = ptr;
  dest->mem_size = size;
  dest->state = BLOCK_LIVE;
  dest->internal = internal;

  pthread_mutex_unlock(&mem_table.lock);
}

HIDDEN FreeResult table_remove(void *ptr, size_t *old_size) {
  pthread_mutex_lock(&mem_table.lock);

  HashEntry *target = lookup(ptr);
  FreeResult result = FREE_OK;

  if (target == NULL) {
    result = FREE_INVALID;
  } else if (target->state == BLOCK_LIVE) {
    if (old_size != NULL) {
      (*old_size) = target->mem_size;
    }

    target->state = BLOCK_FREED;
    mem_table.live--;
    mem_table.tombstones++;
  } else {
    result = FREE_DOUBLE;
  }

  pthread_mutex_unlock(&mem_table.lock);
  return result;
}

HIDDEN void table_leaks(u64 *blocks, u64 *bytes) {
  pthread_mutex_lock(&mem_table.lock);
  (*blocks) = 0;
  (*bytes) = 0;

  for (size_t idx = 0; idx < mem_table.capacity; idx++) {
    const HashEntry *e = mem_table.entries + idx;
    if (e->state == BLOCK_LIVE && !e->internal) {
      (*blocks)++;
      (*bytes) += e->mem_size;
    }
  }
  pthread_mutex_unlock(&mem_table.lock);
}
