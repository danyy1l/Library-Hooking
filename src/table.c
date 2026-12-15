#include "table.h"
#include "types.h"
#include <stddef.h>
#include <stdlib.h>
#include <sys/mman.h>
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
  HashEntry *entries; /**< Slot array, allocated with mmap */
  size_t capacity;    /**< Number of slots (power of 2) */
  size_t live;        /**< Slots in BLOCK_LIVE state */
  size_t tombstones;  /**< Slots in BLOCK_FREED state */
  u32 shift;          /**< 64 - log2(capacity), selects top bits of hash */
} HashTable;

/* Static storage starts zeroed */
static HashTable mem_table;

/* Standard Fibonacci hashing, constant is 2^64 / phi */
static size_t hash_ptr(void *ptr, u32 shift) {
  uintptr_t k = (uintptr_t)ptr;
  return (size_t)((k * 0x9e3779b97f4a7c15ULL) >> shift);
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

HIDDEN HashEntry *table_find(void *ptr) {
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

HIDDEN void table_insert(void *ptr, size_t size) {
  if (mem_table.entries == NULL) {
    if (!table_resize(TABLE_INIT_CAP)) {
      static const char msg[] = "ERROR: cannot create table. Aborting...\n";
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
    abort();
  }

  if (dest == tomb) {
    mem_table.tombstones--;
  }
  mem_table.live++;

  dest->key_ptr = ptr;
  dest->mem_size = size;
  dest->state = BLOCK_LIVE;
}

HIDDEN void table_mark_free(HashEntry *e) {
  e->state = BLOCK_FREED;
  mem_table.live--;
  mem_table.tombstones++;
}

HIDDEN void table_leaks(u64 *blocks, u64 *bytes) {
  (*blocks) = 0;
  (*bytes) = 0;

  for (size_t idx = 0; idx < mem_table.capacity; idx++) {
    const HashEntry *e = mem_table.entries + idx;
    if (e->state == BLOCK_LIVE) {
      (*blocks)++;
      (*bytes) += e->mem_size;
    }
  }
}
