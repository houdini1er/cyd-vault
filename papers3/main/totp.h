// Codes 2FA TOTP (RFC 6238, HMAC-SHA1) et decodage Base32 (RFC 4648)
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <mbedtls/md.h>
#include <mbedtls/platform_util.h>

// Ignore espaces, tirets et '=' ; insensible a la casse. Renvoie la longueur ou -1
inline int base32Decode(const char* s, uint8_t* out, size_t max) {
  uint32_t buf = 0;
  int bits = 0;
  size_t n = 0;
  for (; *s; s++) {
    char c = *s;
    int v;
    if (c == ' ' || c == '-' || c == '=') continue;
    if (c >= 'a' && c <= 'z') c -= 32;
    if (c >= 'A' && c <= 'Z') v = c - 'A';
    else if (c >= '2' && c <= '7') v = c - '2' + 26;
    else return -1;
    buf = (buf << 5) | (uint32_t)v;
    bits += 5;
    if (bits >= 8) {
      if (n >= max) return -1;
      bits -= 8;
      out[n++] = (uint8_t)(buf >> bits);
    }
  }
  return (int)n;
}

// HOTP (RFC 4226) avec compteur = temps / periode. Renvoie -1 en cas d'erreur
inline int32_t totpCode(const uint8_t* key, size_t len, uint64_t counter, int digits) {
  uint8_t msg[8], mac[20];
  for (int i = 7; i >= 0; i--) {
    msg[i] = (uint8_t)counter;
    counter >>= 8;
  }
  if (mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA1), key, len, msg, 8, mac) != 0)
    return -1;
  int off = mac[19] & 0x0F;
  uint32_t bin = ((uint32_t)(mac[off] & 0x7F) << 24) | ((uint32_t)mac[off + 1] << 16) |
                 ((uint32_t)mac[off + 2] << 8) | mac[off + 3];
  mbedtls_platform_zeroize(mac, sizeof(mac));
  uint32_t mod = 1;
  for (int i = 0; i < digits; i++) mod *= 10;
  return (int32_t)(bin % mod);
}
