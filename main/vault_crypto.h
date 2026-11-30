// Format et chiffrement du coffre : PBKDF2-HMAC-SHA256 + AES-256-GCM
#pragma once
#include <stdint.h>
#include <string.h>
#include <mbedtls/gcm.h>
#include <mbedtls/md.h>
#include <mbedtls/pkcs5.h>
#include <mbedtls/platform_util.h>
#include <mbedtls/version.h>

constexpr int MAX_ENTRIES = 50;
constexpr size_t NAME_LEN = 25;    // 24 caracteres + fin de chaine
constexpr size_t USER_LEN = 41;
constexpr size_t PWD_LEN = 65;
constexpr size_t MASTER_LEN = 65;
constexpr uint32_t KDF_ITER = 20000;  // plus haut = plus sur mais plus lent

struct Entry {
  char name[NAME_LEN];
  char user[USER_LEN];
  char pwd[PWD_LEN];
};

// Taille fixe : le fichier ne revele pas le nombre d'entrees
struct VaultData {
  uint16_t count;
  Entry e[MAX_ENTRIES];
};

// En-tete en clair, mais authentifie par GCM
struct VaultHeader {
  char magic[4];     // "CYDV"
  uint8_t version;   // 1
  uint8_t salt[16];
  uint8_t iter[4];   // petit-boutiste
  uint8_t iv[12];
};

constexpr size_t TAG_LEN = 16;
constexpr size_t VAULT_FILE_SIZE = sizeof(VaultHeader) + TAG_LEN + sizeof(VaultData);

inline bool deriveKey(const char* master, const uint8_t salt[16], uint32_t iter, uint8_t key[32]) {
#if MBEDTLS_VERSION_NUMBER >= 0x03050000
  return mbedtls_pkcs5_pbkdf2_hmac_ext(MBEDTLS_MD_SHA256, (const unsigned char*)master,
                                       strlen(master), salt, 16, iter, 32, key) == 0;
#else
  mbedtls_md_context_t md;
  mbedtls_md_init(&md);
  bool ok = mbedtls_md_setup(&md, mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), 1) == 0 &&
            mbedtls_pkcs5_pbkdf2_hmac(&md, (const unsigned char*)master, strlen(master),
                                      salt, 16, iter, 32, key) == 0;
  mbedtls_md_free(&md);
  return ok;
#endif
}

// iv doit etre aleatoire et different a chaque ecriture
inline bool vaultSeal(const VaultData& data, const uint8_t key[32], const uint8_t salt[16],
                      uint32_t iter, const uint8_t iv[12], uint8_t out[VAULT_FILE_SIZE]) {
  VaultHeader h;
  memcpy(h.magic, "CYDV", 4);
  h.version = 1;
  memcpy(h.salt, salt, 16);
  for (int i = 0; i < 4; i++) h.iter[i] = (uint8_t)(iter >> (8 * i));
  memcpy(h.iv, iv, 12);
  memcpy(out, &h, sizeof(h));

  mbedtls_gcm_context gcm;
  mbedtls_gcm_init(&gcm);
  bool ok = mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES, key, 256) == 0 &&
            mbedtls_gcm_crypt_and_tag(&gcm, MBEDTLS_GCM_ENCRYPT, sizeof(VaultData),
                                      iv, 12, out, sizeof(h),
                                      (const unsigned char*)&data,
                                      out + sizeof(h) + TAG_LEN,
                                      TAG_LEN, out + sizeof(h)) == 0;
  mbedtls_gcm_free(&gcm);
  return ok;
}

// Renvoie false si mot de passe faux ou fichier altere
inline bool vaultOpen(const uint8_t* in, size_t len, const char* master, VaultData& data,
                      uint8_t key[32], uint8_t salt[16], uint32_t& iter) {
  if (len != VAULT_FILE_SIZE) return false;
  VaultHeader h;
  memcpy(&h, in, sizeof(h));
  if (memcmp(h.magic, "CYDV", 4) != 0 || h.version != 1) return false;
  uint32_t it = 0;
  for (int i = 0; i < 4; i++) it |= (uint32_t)h.iter[i] << (8 * i);
  if (it < 1000 || it > 500000) return false;
  if (!deriveKey(master, h.salt, it, key)) return false;

  mbedtls_gcm_context gcm;
  mbedtls_gcm_init(&gcm);
  bool ok = mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES, key, 256) == 0 &&
            mbedtls_gcm_auth_decrypt(&gcm, sizeof(VaultData), h.iv, 12, in, sizeof(h),
                                     in + sizeof(h), TAG_LEN,
                                     in + sizeof(h) + TAG_LEN, (unsigned char*)&data) == 0;
  mbedtls_gcm_free(&gcm);

  if (!ok || data.count > MAX_ENTRIES) {
    mbedtls_platform_zeroize(&data, sizeof(data));
    mbedtls_platform_zeroize(key, 32);
    return false;
  }
  for (int i = 0; i < MAX_ENTRIES; i++) {
    data.e[i].name[NAME_LEN - 1] = 0;
    data.e[i].user[USER_LEN - 1] = 0;
    data.e[i].pwd[PWD_LEN - 1] = 0;
  }
  memcpy(salt, h.salt, 16);
  iter = it;
  return true;
}
