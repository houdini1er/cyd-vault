// strlcpy / strlcat : absentes de la glibc avant 2.38 (Raspberry Pi OS Bookworm)
#pragma once
#include <stddef.h>
#include <string.h>

#if defined(__GLIBC__) && (__GLIBC__ < 2 || (__GLIBC__ == 2 && __GLIBC_MINOR__ < 38))
inline size_t strlcpy(char* d, const char* s, size_t n) {
  size_t len = strlen(s);
  if (n) {
    size_t c = len < n - 1 ? len : n - 1;
    memcpy(d, s, c);
    d[c] = 0;
  }
  return len;
}
inline size_t strlcat(char* d, const char* s, size_t n) {
  size_t dl = strnlen(d, n);
  if (dl == n) return n + strlen(s);
  return dl + strlcpy(d + dl, s, n - dl);
}
#endif
