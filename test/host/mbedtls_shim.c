// mbedtls API used by tapo_klap.c, implemented on the host with the system's
// OpenSSL libcrypto (linked by full path; no OpenSSL headers needed). This is
// only for the host test: the firmware uses ESP-IDF's real mbedtls.
#include <string.h>
#include "mbedtls/aes.h"
#include "mbedtls/sha1.h"
#include "mbedtls/sha256.h"
typedef struct { unsigned int rd_key[60]; int rounds; } AES_KEY;
unsigned char *SHA1(const unsigned char *d, size_t n, unsigned char *md);
unsigned char *SHA256(const unsigned char *d, size_t n, unsigned char *md);
int AES_set_encrypt_key(const unsigned char *k, const int bits, AES_KEY *key);
int AES_set_decrypt_key(const unsigned char *k, const int bits, AES_KEY *key);
void AES_cbc_encrypt(const unsigned char *in, unsigned char *out, size_t len,
                     const AES_KEY *key, unsigned char *ivec, const int enc);
typedef struct { unsigned char buf[4096]; size_t n; } shactx;
int mbedtls_sha1(const unsigned char *i, size_t n, unsigned char o[20]) { SHA1(i, n, o); return 0; }
int mbedtls_sha256(const unsigned char *i, size_t n, unsigned char *o, int is224) { (void)is224; SHA256(i, n, o); return 0; }
// Streaming SHA-256 by buffering (inputs here are small).
_Static_assert(sizeof(mbedtls_sha256_context) >= sizeof(size_t), "ctx");
static unsigned char g_buf[8192]; static size_t g_n;
void mbedtls_sha256_init(mbedtls_sha256_context *c) { (void)c; g_n = 0; }
void mbedtls_sha256_free(mbedtls_sha256_context *c) { (void)c; }
int mbedtls_sha256_starts(mbedtls_sha256_context *c, int is224) { (void)c; (void)is224; g_n = 0; return 0; }
int mbedtls_sha256_update(mbedtls_sha256_context *c, const unsigned char *i, size_t n) { (void)c; if (g_n + n > sizeof g_buf) return -1; memcpy(g_buf + g_n, i, n); g_n += n; return 0; }
int mbedtls_sha256_finish(mbedtls_sha256_context *c, unsigned char *o) { (void)c; SHA256(g_buf, g_n, o); return 0; }
void mbedtls_aes_init(mbedtls_aes_context *c) { memset(c, 0, sizeof *c); }
void mbedtls_aes_free(mbedtls_aes_context *c) { (void)c; }
int mbedtls_aes_setkey_enc(mbedtls_aes_context *c, const unsigned char *k, unsigned int b) { c->enc = 1; return AES_set_encrypt_key(k, (int)b, (AES_KEY *)c->opaque); }
int mbedtls_aes_setkey_dec(mbedtls_aes_context *c, const unsigned char *k, unsigned int b) { c->enc = 0; return AES_set_decrypt_key(k, (int)b, (AES_KEY *)c->opaque); }
int mbedtls_aes_crypt_cbc(mbedtls_aes_context *c, int mode, size_t n, unsigned char iv[16], const unsigned char *i, unsigned char *o)
{ if (n % 16) return -1; AES_cbc_encrypt(i, o, n, (const AES_KEY *)c->opaque, iv, mode == MBEDTLS_AES_ENCRYPT); return 0; }
