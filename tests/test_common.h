#ifndef TEST_COMMON_H
#define TEST_COMMON_H

#include "types.h"
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* Writes a literal without counting its length */
#define WRITE_LIT(fd, s) write((fd), (s), sizeof(s) - 1)

/* Converts __LINE__ (int) into literal: XSTR expands, STR stringifies */
#define STR(x) #x
#define XSTR(x) STR(x)

/* Usage: FAIL("msg\n");
 * Returns: tests/test_x.c:57:func_name: FAIL: msg */
#define FAIL(msg) fail(__FILE__ ":" XSTR(__LINE__), __func__, (msg))

static inline _Noreturn void fail(const char *loc, const char *func,
                                  const char *msg) {
  write(STDOUT_FILENO, loc, strlen(loc));
  WRITE_LIT(STDOUT_FILENO, ":");
  write(STDOUT_FILENO, func, strlen(func));
  WRITE_LIT(STDOUT_FILENO, ": FAIL: ");
  write(STDOUT_FILENO, msg, strlen(msg));
  exit(EXIT_FAILURE);
}

#endif
