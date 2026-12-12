#include "fmt.h"
#include "types.h"
#include <errno.h>
#include <stddef.h>
#include <stdlib.h>
#include <unistd.h>

// typedef struct {
//   int fd;
//   size_t len;
//   char buf[512];
// } Writer;

size_t fmt_u64_dec(u64 v, char *out) {
  char reversed[FMT_DEC_MAX];
  size_t i = 0;

  do {
    reversed[i] = (char)('0' + v % 10);
    v /= 10;
    i++;

  } while (v != 0);

  size_t j = 0;
  for (j = 0; i > 0; j++) {
    out[j] = reversed[--i];
  }

  return j;
}

size_t fmt_u64_hex(u64 v, char *out) {
  char reversed[FMT_HEX_MAX];
  size_t i = 0;

  char c;
  u8 val = 0;
  do {
    val = v % 16;
    if (val >= 10) {
      c = (char)(val - 10 + 'a');
    } else {
      c = (char)(val + '0');
    }
    reversed[i] = c;

    // Advance
    v >>= 4;
    i++;
  } while (v != 0);

  size_t j = 0;
  for (j = 0; i > 0; j++) {
    out[j] = reversed[--i];
  }

  return j;
}

void w_init(Writer *w, int fd) {
  w->fd = fd;
  w->len = 0;
}

void w_str(Writer *w, const char *s) {
  if (s == NULL) {
    s = "(null)";
  }

  for (size_t i = 0; s[i] != '\0'; i++) {
    if (w->len == sizeof(w->buf)) {
      w_flush(w);
    }

    w->buf[w->len++] = s[i];
  }
}

void w_dec(Writer *w, u64 v) {
  if (sizeof(w->buf) - w->len < FMT_DEC_MAX) {
    w_flush(w);
  }

  w->len += fmt_u64_dec(v, w->buf + w->len);
}
void w_hex(Writer *w, u64 v) {
  w_str(w, "0x");
  if (sizeof(w->buf) - w->len < FMT_HEX_MAX) {
    w_flush(w);
  }

  w->len += fmt_u64_hex(v, w->buf + w->len);
}

void w_flush(Writer *w) {
  size_t done = 0;

  while (done < w->len) {
    ssize_t n = write(w->fd, w->buf + done, w->len - done);

    if (n < 0) {
      if (errno == EINTR)
        continue;
    }

    done += (size_t)n;
  }

  w->len = 0;
}
