/**
 * @file fmt.h
 * @brief Number formatting and buffered output without stdio.
 *
 * The detector runs inside malloc/free, where stdio cannot be used
 * (it may allocate memory or take locks). These functions convert
 * numbers to text on the stack and write with write(2)
 */

#ifndef FMT_H
#define FMT_H

#include "types.h"
#include <stddef.h>

/** @name Conversion buffer sizes
 **@{*/
#define FMT_DEC_MAX 20 /**< Max digits of a u64 in decimal (UINT64_MAX) */
#define FMT_HEX_MAX 16 /**< Max digits of a u64 in hexadecimal */
/**@}*/

/** @name Number to text
 **@{*/

/**
 * @brief Writes @p v in decimal.
 * @param v   Value to convert.
 * @param out Output buffer, at least FMT_DEC_MAX bytes. No '\0' is added.
 * @return Number of characters written.
 */
HIDDEN size_t fmt_u64_dec(u64 v, char *out);

/**
 * @brief Writes @p v in lowercase hexadecimal, without the 0x prefix.
 * @param v   Value to convert.
 * @param out Output buffer, at least FMT_HEX_MAX bytes. No '\0' is added.
 * @return Number of characters written.
 */
HIDDEN size_t fmt_u64_hex(u64 v, char *out);
/**@}*/

/** @name Buffered writer
 **@{*/

/** Accumulates text and sends it with a single write(2) */
typedef struct {
  int fd;        /**< Destination file descriptor */
  size_t len;    /**< Bytes used in buf */
  char buf[512]; /**< Pending output */
} Writer;

/** @brief Initializes an empty writer for @p fd. */
HIDDEN void w_init(Writer *w, int fd);

/** @brief Appends a string; NULL is written as "(null)". */
HIDDEN void w_str(Writer *w, const char *s);

/** @brief Appends @p v in decimal. */
HIDDEN void w_dec(Writer *w, u64 v);

/** @brief Appends @p v in hexadecimal with the "0x" prefix. */
HIDDEN void w_hex(Writer *w, u64 v);

/**
 * @brief Writes the pending output and empties the buffer.
 *
 * Retries on partial writes and EINTR; gives up on any other error.
 */
HIDDEN void w_flush(Writer *w);
/**@}*/

#endif
