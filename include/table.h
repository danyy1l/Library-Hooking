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
  bool internal;    /**< Allocated by the dynamic linker: not reported */
} HashEntry;

/**
 * Result of table_remove(). The lookup, the classification and the state
 * change happen under a single lock, so no other thread can modify the
 * entry in between.
 */
typedef enum {
  FREE_OK,     /**< Block was live: now marked as freed */
  FREE_DOUBLE, /**< Block was already freed (double free) */
  FREE_INVALID /**< Pointer not in the table (invalid free) */
} FreeResult;
/**@}*/

/** @name Table operations
 **@{*/

/**
 * @brief Registers pthread_atfork handlers for the table lock
 *
 * fork() copies the whole address space but only the calling thread. If
 * another thread held the table lock at that moment, the child would
 * inherit it locked with no thread left to release it, and its first
 * malloc would block forever. The handlers take the lock just before the
 * fork, so the copy is consistent, and leave it free in both processes.
 *
 * Call once, from the detectors constructor, with the reentrancy guard
 * set: pthread_atfork may allocate memory
 */
HIDDEN void table_register_fork_handlers(void);

/**
 * @brief Registers a block as live.
 *
 * If the table already has an entry for @p ptr (the allocator reused a
 * freed address), that entry is reactivated instead of adding a new one.
 *
 * @param ptr      Address returned by the allocator.
 * @param size     Size of the block, in bytes.
 * @param internal true if the dynamic linker made the allocation (e.g. the
 *                 TLS of a new thread). Internal blocks are tracked so that
 *                 their free works, but are not reported as leaks.
 */
HIDDEN void table_insert(void *ptr, size_t size, bool internal);

/**
 * @brief Marks a block as freed, classifying the free.
 *
 * Looks up @p ptr and, if its entry is live, turns it into a tombstone
 * and updates the counters.
 *
 * @param ptr Pointer passed to free().
 * @param[out] old_size Size of the freed block, written only on FREE_OK.
 *                      May be NULL.
 * @return FREE_OK if the block was live, FREE_DOUBLE if it was already
 *         freed, FREE_INVALID if the pointer is not in the table.
 */
HIDDEN FreeResult table_remove(void *ptr, size_t *old_size);

/**
 * @brief Counts the blocks still live (leaked at exit).
 * @param[out] blocks Number of live blocks.
 * @param[out] bytes  Sum of their sizes.
 */
HIDDEN void table_leaks(u64 *blocks, u64 *bytes);
/**@}*/

#endif
