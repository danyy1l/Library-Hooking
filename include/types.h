/**
 * @file types.h
 * @author Danyyil Shykerynets
 * @brief Global data types definitions
 * @version 1.0
 * @date 2026-02-09
 */

#ifndef _TYPES_H
#define _TYPES_H

#include <stdbool.h>
#include <stdint.h>
#include <sys/types.h>

/** @name Integer and floating point data types
 **@{*/
typedef uint8_t u8;   /**< Entero sin signo 8 bit.  [0, 255] */
typedef int32_t i32;  /**< Entero con signo 32 bit. [-2^31, 2^31 - 1] */
typedef int64_t i64;  /**< Entero con signo 64 bit. [-2^63, 2^63 - 1] */
typedef uint32_t u32; /**< Entero sin signo 32 bit. [0, 2^32 - 1] */
typedef uint64_t u64; /**< Entero sin signo 64 bit. [0, 2^64 - 1] */
typedef float f32;    /**< Float 32 bit. 7 dig. precision */
typedef double f64;   /**< Float 64 bit. 15 dig. precision */
/**@}*/

/** @name Memory sizes */
/**@*/
#define KiB(n) ((u64)(n) << 10) /**< KiloByte */
#define MiB(n) ((u64)(n) << 20) /**< MegaByte */
#define GiB(n) ((u64)(n) << 30) /**< GigaByte */
/**@*/

#define HIDDEN __attribute__((visibility("hidden")))

#endif
