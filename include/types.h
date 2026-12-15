/**
 * @file types.h
 * @author Danyyil Shykerynets
 * @brief Global data types definitions
 * @version 1.0
 * @date 2026-02-09
 */

#ifndef TYPES_H
#define TYPES_H

#include <stdbool.h>
#include <stdint.h>
#include <sys/types.h>

/** @name Integer and floating point data types
 **@{*/
typedef int8_t i8;    /**< Signed int 8 bit.  [-128, 127] */
typedef int32_t i32;  /**< Signed int 32 bit. [-2^31, 2^31 - 1] */
typedef int64_t i64;  /**< Signed int 64 bit. [-2^63, 2^63 - 1] */
typedef uint8_t u8;   /**< Unsigned int 8 bit.  [0, 255] */
typedef uint32_t u32; /**< Unsigned int 32 bit. [0, 2^32 - 1] */
typedef uint64_t u64; /**< Unsigned int 64 bit. [0, 2^64 - 1] */
typedef float f32;    /**< Float 32 bit. 7 dig. precision */
typedef double f64;   /**< Float 64 bit. 15 dig. precision */
/**@}*/

/** @name Memory sizes */
/**@{*/
#define KiB(n) ((u64)(n) << 10) /**< KiloByte */
#define MiB(n) ((u64)(n) << 20) /**< MegaByte */
#define GiB(n) ((u64)(n) << 30) /**< GigaByte */
/**@}*/

/** @name Symbol visibility */
/**@{*/
/**
 * Keeps symbol visible to the other files of the .so but does not
 * export it from the library. Used on internal functions shared between files
 */
#define HIDDEN __attribute__((visibility("hidden")))
/**@}*/

#endif
