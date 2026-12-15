/**
 * @file table.h
 * @brief Hash table of tracked heap blocks.
 *
 * Maps each pointer returned by the allocator to its size and state
 * Freed entries are kept as tombstones so that a second free of the
 * same pointer can be detected
 */

#ifndef TABLE_H
#define TABLE_H

#include "types.h"
#include <stddef.h>

/** @name Data types
 **@{*/

/** State of a table slot */
typedef enum {
  BLOCK_EMPTY = 0, /**< Slot never used (zero-initialized memory) */
  BLOCK_LIVE,      /**< Allocated block, not freed yet */
  BLOCK_FREED      /**< Freed block (tombstone): keeps its pointer */
} BlockState;

/** Tracked heap block */
typedef struct {
  void *key_ptr;    /**< Address returned by the allocator (hash key) */
  size_t mem_size;  /**< Size requested by the program, in bytes */
  BlockState state; /**< Current state of the slot */
} HashEntry;

/**@}*/

/** @name Table operations
 **@{*/

/**
 * @brief Looks up the entry of a pointer.
 * @param ptr Address to look up.
 * @return The entry (BLOCK_LIVE or BLOCK_FREED), or NULL if the pointer
 *         is not in the table.
 */
HIDDEN HashEntry *table_find(void *ptr);

/**
 * @brief Registers a block as live.
 *
 * If the table already has an entry for @p ptr (the allocator reused a
 * freed address), that entry is reactivated instead of adding a new one.
 *
 * @param ptr  Address returned by the allocator.
 * @param size Size of the block, in bytes.
 */
HIDDEN void table_insert(void *ptr, size_t size);

/**
 * @brief Marks a live block as freed and updates the counters.
 * @param e Entry returned by table_find(); must be BLOCK_LIVE.
 */
HIDDEN void table_mark_free(HashEntry *e);

/**
 * @brief Counts the blocks still live (leaked at exit).
 * @param[out] blocks Number of live blocks.
 * @param[out] bytes  Sum of their sizes.
 */
HIDDEN void table_leaks(u64 *blocks, u64 *bytes);
/**@}*/

#endif
