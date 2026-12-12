#include "types.h"

#define FMT_DEC_MAX 20 // max digits of a u64 in decimal
#define FMT_HEX_MAX 20 // max digits of a u64 in hex

HIDDEN size_t fmt_u64_dec(u64 v, char *out); // writes in out, returns length
HIDDEN size_t fmt_u64_hex(u64 v, char *out); // same, without "0x"

typedef struct {
  int fd;
  size_t len;
  char buf[512];
} Writer;

HIDDEN void w_init(Writer *w, int fd);
HIDDEN void w_str(Writer *w, const char *s);
HIDDEN void w_dec(Writer *w, u64 v);
HIDDEN void w_hex(Writer *w, u64 v); // with prefix "0x"
HIDDEN void w_flush(Writer *w);
