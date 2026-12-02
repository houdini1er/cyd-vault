// Tests sur PC des parties sans materiel : TOTP, Base32, calendrier, format du coffre.
// g++ -std=c++17 -I../main -I../../main host_test.cpp -lsodium -lmbedcrypto -o host_test && ./host_test
#include <stdio.h>
#include <stdlib.h>
#include "azerty_fr.h"
#include "timeutil.h"
#include "totp.h"
#include "vault2.h"

static int failures = 0;
#define CHECK(c)                                              \
  do {                                                        \
    if (!(c)) {                                               \
      printf("ECHEC ligne %d : %s\n", __LINE__, #c);          \
      failures++;                                             \
    }                                                         \
  } while (0)

static void testTotp() {
  // RFC 6238, annexe B (SHA-1, 8 chiffres), cle "12345678901234567890"
  uint8_t key[40];
  int n = base32Decode("GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ", key, sizeof(key));
  CHECK(n == 20 && memcmp(key, "12345678901234567890", 20) == 0);
  CHECK(base32Decode("gezd gnbv-gy3t qojq====", key, sizeof(key)) == 10);
  CHECK(base32Decode("ABC1", key, sizeof(key)) == -1);  // '1' n'existe pas en Base32
  n = base32Decode("GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ", key, sizeof(key));
  const struct { uint64_t t; int32_t code; } V[] = {{59, 94287082},         {1111111109, 7081804},
                                                    {1111111111, 14050471}, {1234567890, 89005924},
                                                    {2000000000, 69279037}, {20000000000ULL, 65353130}};
  for (auto& v : V) CHECK(totpCode(key, n, v.t / 30, 8) == v.code);
  CHECK(totpCode(key, n, 59 / 30, 6) == 287082);
}

static void testCalendar() {
  CHECK(daysFromCivil(1970, 1, 1) == 0);
  CHECK(daysFromCivil(2026, 12, 1) == 20788);
  for (int64_t z = -800000; z < 800000; z += 37) {
    int y, m, d;
    civilFromDays(z, y, m, d);
    CHECK(daysFromCivil(y, m, d) == z);
  }
  CHECK(daysInMonth(2024, 2) == 29 && daysInMonth(2026, 2) == 28 && daysInMonth(2100, 2) == 28);
  // Heure d'ete 2026 : 29 mars 01:00 UTC -> 25 octobre 01:00 UTC
  int64_t start = daysFromCivil(2026, 3, 29) * 86400 + 3600;
  int64_t end = daysFromCivil(2026, 10, 25) * 86400 + 3600;
  CHECK(lastSundayUtc(2026, 3) == start && lastSundayUtc(2026, 10) == end);
  CHECK(!euSummer(start - 1) && euSummer(start) && euSummer(end - 1) && !euSummer(end));
}

static Vault2 a, b;

static void testVault() {
  memset(&a, 0, sizeof(a));
  a.count = 2;
  strcpy(a.e[0].name, "banque");
  strcpy(a.e[0].pwd, "correct-horse-battery-staple");
  strcpy(a.e[1].name, "mail");
  a.e[1].totpLen = 20;
  memcpy(a.e[1].totp, "12345678901234567890", 20);
  KdfParams p;
  randombytes_buf(p.salt, 16);
  p.ops = 2;
  p.memKiB = 256;  // petit pour le test
  uint8_t key[32], key2[32], iv[12] = {1, 2, 3};
  static uint8_t file[V2_FILE_SIZE];
  CHECK(v2Derive("mot de passe maitre", p, key));
  CHECK(v2Seal(a, key, p, iv, file));
  KdfParams q;
  CHECK(v2Open(file, sizeof(file), "mot de passe maitre", b, key2, q));
  CHECK(memcmp(key, key2, 32) == 0 && q.ops == 2 && q.memKiB == 256);
  CHECK(b.count == 2 && strcmp(b.e[0].pwd, a.e[0].pwd) == 0 && b.e[1].totpLen == 20);
  CHECK(b.e[1].digits == 6 && b.e[1].period == 30);  // valeurs corrigees par v2Sanitize
  CHECK(!v2Open(file, sizeof(file), "mauvais", b, key2, q));
  file[sizeof(V2Header) + 40] ^= 1;  // donnees alterees
  CHECK(!v2Open(file, sizeof(file), "mot de passe maitre", b, key2, q));
  file[sizeof(V2Header) + 40] ^= 1;
  file[20] ^= 1;  // en-tete (sel) altere : authentifie par GCM
  CHECK(!v2Open(file, sizeof(file), "mot de passe maitre", b, key2, q));
}

static void testImportV1() {
  static VaultData v1, v1b;
  memset(&v1, 0, sizeof(v1));
  v1.count = 1;
  strcpy(v1.e[0].name, "ancien");
  strcpy(v1.e[0].user, "moi");
  strcpy(v1.e[0].pwd, "Xy7#abcdefgh");
  uint8_t salt[16] = {9}, key[32], iv[12] = {4}, file[VAULT_FILE_SIZE];
  CHECK(deriveKey("maitre-v1", salt, 1000, key));
  CHECK(vaultSeal(v1, key, salt, 1000, iv, file));
  uint32_t iter;
  CHECK(vaultOpen(file, sizeof(file), "maitre-v1", v1b, key, salt, iter) && iter == 1000);
  v1ToV2(v1b, b, 1767225600);
  CHECK(b.count == 1 && strcmp(b.e[0].user, "moi") == 0 && strcmp(b.e[0].pwd, "Xy7#abcdefgh") == 0);
  CHECK(b.e[0].created == 1767225600 && b.e[0].totpLen == 0);
}

static void testAzerty() {
  KbStroke k;
  // Tous les caracteres du generateur et du clavier de l'appareil ont une touche
  const char* all =
      "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"
      "!@#$%^&*()-_=+[]{};:,.?~`\\|\"'<>/ ";
  for (const char* p = all; *p; p++) {
    if (!azertyStroke(*p, k)) printf("  sans touche : '%c'\n", *p);
    CHECK(azertyStroke(*p, k));
  }
  CHECK(azertyStroke('a', k) && k.key == 0x14 && k.mod == 0);
  CHECK(azertyStroke('Q', k) && k.key == 0x04 && k.mod == KB_SHIFT);
  CHECK(azertyStroke('m', k) && k.key == 0x33);
  CHECK(azertyStroke('1', k) && k.key == 0x1E && k.mod == KB_SHIFT);
  CHECK(azertyStroke('0', k) && k.key == 0x27 && k.mod == KB_SHIFT);
  CHECK(azertyStroke('@', k) && k.key == 0x27 && k.mod == KB_ALTGR && !k.dead);
  CHECK(azertyStroke('~', k) && k.dead);
  CHECK(!azertyStroke('\x01', k));
}

int main() {
  if (sodium_init() < 0) return 1;
  testTotp();
  testCalendar();
  testVault();
  testImportV1();
  testAzerty();
  printf(failures ? "%d echec(s)\n" : "Tous les tests passent\n", failures);
  return failures ? 1 : 0;
}
