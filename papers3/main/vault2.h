// Format v2 du coffre (M5PaperS3) : Argon2id + AES-256-GCM, 200 entrees, codes 2FA
// Le format v1 (CYD, PBKDF2) reste lisible pour l'import : voir ../../main/vault_crypto.h
#pragma once
#include <stdint.h>
#include <string.h>
#include <mbedtls/gcm.h>
#include <mbedtls/platform_util.h>
#include <sodium.h>
#include "vault_crypto.h"  // format v1 : TAG_LEN, VaultData, vaultOpen

constexpr int V2_MAX = 200;
constexpr size_t V2_NAME = 33;    // 32 caracteres + fin de chaine
constexpr size_t V2_USER = 65;
constexpr size_t V2_PWD = 97;     // place pour une phrase de passe de 8 mots
constexpr size_t V2_TOTP = 40;    // cle 2FA brute, jusqu'a 320 bits
constexpr size_t V2_MASTER = 97;

constexpr uint8_t KDF_ARGON2ID = 2;
constexpr uint32_t ARGON_MEM_KIB = 2048;  // memoire par defaut (en PSRAM)
constexpr uint32_t ARGON_OPS_MIN = 2;

struct Item {
  char name[V2_NAME];
  char user[V2_USER];
  char pwd[V2_PWD];
  uint8_t totp[V2_TOTP];
  uint8_t totpLen;   // 0 = pas de 2FA
  uint8_t digits;    // 6 ou 8
  uint8_t period;    // secondes, 30 en general
  uint8_t reserved;
  uint32_t created;  // heure Unix UTC, 0 = inconnue
  uint32_t changed;  // dernier changement du mot de passe
};

// Taille fixe : le fichier ne revele pas le nombre d'entrees
struct Vault2 {
  uint16_t count;
  uint16_t reserved;
  Item e[V2_MAX];
};

// En-tete en clair, mais authentifie par GCM
struct V2Header {
  char magic[4];       // "CYDV"
  uint8_t version;     // 2
  uint8_t kdf;         // 2 = Argon2id
  uint8_t salt[16];
  uint8_t ops[4];      // nombre de passes, petit-boutiste
  uint8_t memKiB[4];   // memoire en Kio, petit-boutiste
  uint8_t iv[12];
};

constexpr size_t V2_FILE_SIZE = sizeof(V2Header) + TAG_LEN + sizeof(Vault2);

struct KdfParams {
  uint8_t salt[16];
  uint32_t ops;
  uint32_t memKiB;
};

static_assert(crypto_pwhash_SALTBYTES == 16, "sel de 16 octets attendu");

inline bool argonParamsValid(uint32_t ops, uint32_t memKiB) {
  return ops >= 1 && ops <= 32 && memKiB >= 64 && memKiB <= 16384;
}

// Argon2id (RFC 9106). La memoire de travail est allouee puis liberee par libsodium.
inline bool v2Derive(const char* master, const KdfParams& p, uint8_t key[32]) {
  if (!argonParamsValid(p.ops, p.memKiB)) return false;
  return crypto_pwhash(key, 32, master, strlen(master), p.salt, p.ops,
                       (size_t)p.memKiB * 1024, crypto_pwhash_ALG_ARGON2ID13) == 0;
}

static inline void putLE(uint8_t* d, uint32_t v) {
  for (int i = 0; i < 4; i++) d[i] = (uint8_t)(v >> (8 * i));
}
static inline uint32_t getLE(const uint8_t* d) {
  uint32_t v = 0;
  for (int i = 0; i < 4; i++) v |= (uint32_t)d[i] << (8 * i);
  return v;
}

// iv doit etre aleatoire et different a chaque ecriture
inline bool v2Seal(const Vault2& data, const uint8_t key[32], const KdfParams& p,
                   const uint8_t iv[12], uint8_t* out) {
  V2Header h;
  memcpy(h.magic, "CYDV", 4);
  h.version = 2;
  h.kdf = KDF_ARGON2ID;
  memcpy(h.salt, p.salt, 16);
  putLE(h.ops, p.ops);
  putLE(h.memKiB, p.memKiB);
  memcpy(h.iv, iv, 12);
  memcpy(out, &h, sizeof(h));

  mbedtls_gcm_context gcm;
  mbedtls_gcm_init(&gcm);
  bool ok = mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES, key, 256) == 0 &&
            mbedtls_gcm_crypt_and_tag(&gcm, MBEDTLS_GCM_ENCRYPT, sizeof(Vault2), iv, 12, out,
                                      sizeof(h), (const unsigned char*)&data,
                                      out + sizeof(h) + TAG_LEN, TAG_LEN, out + sizeof(h)) == 0;
  mbedtls_gcm_free(&gcm);
  return ok;
}

// Lit les parametres de l'en-tete sans dechiffrer. false si ce n'est pas un coffre v2
inline bool v2Params(const uint8_t* in, size_t len, KdfParams& p) {
  if (len != V2_FILE_SIZE) return false;
  V2Header h;
  memcpy(&h, in, sizeof(h));
  if (memcmp(h.magic, "CYDV", 4) != 0 || h.version != 2 || h.kdf != KDF_ARGON2ID) return false;
  memcpy(p.salt, h.salt, 16);
  p.ops = getLE(h.ops);
  p.memKiB = getLE(h.memKiB);
  return argonParamsValid(p.ops, p.memKiB);
}

static inline void v2Sanitize(Vault2& d) {
  for (int i = 0; i < V2_MAX; i++) {
    Item& e = d.e[i];
    e.name[V2_NAME - 1] = 0;
    e.user[V2_USER - 1] = 0;
    e.pwd[V2_PWD - 1] = 0;
    if (e.totpLen > V2_TOTP) e.totpLen = 0;
    if (e.digits != 6 && e.digits != 7 && e.digits != 8) e.digits = 6;
    if (e.period < 10 || e.period > 120) e.period = 30;
  }
}

// Dechiffre avec une cle deja derivee. Renvoie false si cle fausse ou fichier altere
inline bool v2OpenWithKey(const uint8_t* in, size_t len, const uint8_t key[32], Vault2& data) {
  KdfParams p;
  if (!v2Params(in, len, p)) return false;
  V2Header h;
  memcpy(&h, in, sizeof(h));
  mbedtls_gcm_context gcm;
  mbedtls_gcm_init(&gcm);
  bool ok = mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES, key, 256) == 0 &&
            mbedtls_gcm_auth_decrypt(&gcm, sizeof(Vault2), h.iv, 12, in, sizeof(h),
                                     in + sizeof(h), TAG_LEN, in + sizeof(h) + TAG_LEN,
                                     (unsigned char*)&data) == 0;
  mbedtls_gcm_free(&gcm);
  if (!ok || data.count > V2_MAX) {
    mbedtls_platform_zeroize(&data, sizeof(data));
    return false;
  }
  v2Sanitize(data);
  return true;
}

inline bool v2Open(const uint8_t* in, size_t len, const char* master, Vault2& data,
                   uint8_t key[32], KdfParams& p) {
  if (!v2Params(in, len, p) || !v2Derive(master, p, key)) return false;
  if (v2OpenWithKey(in, len, key, data)) return true;
  mbedtls_platform_zeroize(key, 32);
  return false;
}

// Conversion d'un coffre v1 (CYD) : noms, identifiants et mots de passe repris tels quels
inline void v1ToV2(const VaultData& v1, Vault2& v2, uint32_t now) {
  memset(&v2, 0, sizeof(v2));
  int n = v1.count > V2_MAX ? V2_MAX : v1.count;
  for (int i = 0; i < n; i++) {
    Item& e = v2.e[i];
    strlcpy(e.name, v1.e[i].name, sizeof(e.name));
    strlcpy(e.user, v1.e[i].user, sizeof(e.user));
    strlcpy(e.pwd, v1.e[i].pwd, sizeof(e.pwd));
    e.digits = 6;
    e.period = 30;
    e.created = e.changed = now;
  }
  v2.count = (uint16_t)n;
}
