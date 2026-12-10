#include "tapo_klap.h"

#include <string.h>

#include "mbedtls/aes.h"
#include "mbedtls/sha1.h"
#include "mbedtls/sha256.h"

static void sha256(const uint8_t *in, size_t len, uint8_t out[32])
{
    mbedtls_sha256(in, len, out, 0);
}

void klap_auth_hash(const char *user, const char *pass, uint8_t out[KLAP_HASH_LEN])
{
    uint8_t buf[40];
    mbedtls_sha1((const unsigned char *)user, strlen(user), buf);
    mbedtls_sha1((const unsigned char *)pass, strlen(pass), buf + 20);
    sha256(buf, sizeof(buf), out);
}

static void hash3(const uint8_t *a, const uint8_t *b, const uint8_t auth[KLAP_HASH_LEN],
                  uint8_t out[KLAP_HASH_LEN])
{
    uint8_t buf[KLAP_SEED_LEN * 2 + KLAP_HASH_LEN];
    memcpy(buf, a, KLAP_SEED_LEN);
    memcpy(buf + KLAP_SEED_LEN, b, KLAP_SEED_LEN);
    memcpy(buf + KLAP_SEED_LEN * 2, auth, KLAP_HASH_LEN);
    sha256(buf, sizeof(buf), out);
}

void klap_hs1_hash(const uint8_t local[KLAP_SEED_LEN], const uint8_t remote[KLAP_SEED_LEN],
                   const uint8_t auth[KLAP_HASH_LEN], uint8_t out[KLAP_HASH_LEN])
{
    hash3(local, remote, auth, out);
}

void klap_hs2_hash(const uint8_t local[KLAP_SEED_LEN], const uint8_t remote[KLAP_SEED_LEN],
                   const uint8_t auth[KLAP_HASH_LEN], uint8_t out[KLAP_HASH_LEN])
{
    hash3(remote, local, auth, out); // seeds in the opposite order
}

// SHA256(label + local + remote + auth)
static void derive(const char *label, const uint8_t *local, const uint8_t *remote,
                   const uint8_t *auth, uint8_t out[32])
{
    uint8_t buf[3 + KLAP_SEED_LEN * 2 + KLAP_HASH_LEN];
    const size_t l = strlen(label);
    memcpy(buf, label, l);
    memcpy(buf + l, local, KLAP_SEED_LEN);
    memcpy(buf + l + KLAP_SEED_LEN, remote, KLAP_SEED_LEN);
    memcpy(buf + l + KLAP_SEED_LEN * 2, auth, KLAP_HASH_LEN);
    sha256(buf, l + KLAP_SEED_LEN * 2 + KLAP_HASH_LEN, out);
}

void klap_session_init(klap_session_t *s, const uint8_t local[KLAP_SEED_LEN],
                       const uint8_t remote[KLAP_SEED_LEN], const uint8_t auth[KLAP_HASH_LEN])
{
    uint8_t h[32];
    derive("lsk", local, remote, auth, h);
    memcpy(s->key, h, sizeof(s->key));
    derive("iv", local, remote, auth, h);
    memcpy(s->iv, h, sizeof(s->iv));
    // The last 4 bytes of the IV hash, big-endian and SIGNED, are the
    // starting sequence number.
    s->seq = (int32_t)(((uint32_t)h[28] << 24) | ((uint32_t)h[29] << 16) |
                       ((uint32_t)h[30] << 8) | (uint32_t)h[31]);
    derive("ldk", local, remote, auth, h);
    memcpy(s->sig, h, sizeof(s->sig));
}

static void put_seq(uint8_t out[4], int32_t seq)
{
    const uint32_t u = (uint32_t)seq;
    out[0] = (uint8_t)(u >> 24);
    out[1] = (uint8_t)(u >> 16);
    out[2] = (uint8_t)(u >> 8);
    out[3] = (uint8_t)u;
}

static void iv_seq(const klap_session_t *s, uint8_t iv[16])
{
    memcpy(iv, s->iv, 12);
    put_seq(iv + 12, s->seq);
}

size_t klap_encrypted_len(size_t len)
{
    return 32 + (len / 16 + 1) * 16; // PKCS7 always adds 1..16 bytes
}

size_t klap_encrypt(klap_session_t *s, const char *msg, size_t len, uint8_t *out, size_t cap)
{
    const size_t total = klap_encrypted_len(len);
    if (cap < total) return 0;
    // Wraps like a signed 32-bit int would; done in unsigned to avoid
    // signed overflow.
    s->seq = (int32_t)((uint32_t)s->seq + 1u);

    uint8_t *ct = out + 32;
    const size_t ct_len = total - 32;
    memcpy(ct, msg, len);
    const uint8_t pad = (uint8_t)(ct_len - len);
    memset(ct + len, pad, pad);

    uint8_t iv[16];
    iv_seq(s, iv);
    mbedtls_aes_context aes;
    mbedtls_aes_init(&aes);
    int err = mbedtls_aes_setkey_enc(&aes, s->key, 128);
    if (!err) err = mbedtls_aes_crypt_cbc(&aes, MBEDTLS_AES_ENCRYPT, ct_len, iv, ct, ct);
    mbedtls_aes_free(&aes);
    if (err) return 0;

    // signature = SHA256(sig + seq + ciphertext), written in front of the
    // ciphertext.
    uint8_t seqb[4];
    put_seq(seqb, s->seq);
    mbedtls_sha256_context h;
    mbedtls_sha256_init(&h);
    mbedtls_sha256_starts(&h, 0);
    mbedtls_sha256_update(&h, s->sig, sizeof(s->sig));
    mbedtls_sha256_update(&h, seqb, 4);
    mbedtls_sha256_update(&h, ct, ct_len);
    mbedtls_sha256_finish(&h, out);
    mbedtls_sha256_free(&h);
    return total;
}

bool klap_decrypt(const klap_session_t *s, const uint8_t *in, size_t len,
                  char *out, size_t cap)
{
    if (len < 32 + 16 || (len - 32) % 16 != 0) return false;
    const size_t ct_len = len - 32;
    if (cap < ct_len + 1) return false;

    uint8_t iv[16];
    iv_seq(s, iv);
    mbedtls_aes_context aes;
    mbedtls_aes_init(&aes);
    int err = mbedtls_aes_setkey_dec(&aes, s->key, 128);
    if (!err) err = mbedtls_aes_crypt_cbc(&aes, MBEDTLS_AES_DECRYPT, ct_len, iv,
                                          in + 32, (unsigned char *)out);
    mbedtls_aes_free(&aes);
    if (err) return false;

    const uint8_t pad = (uint8_t)out[ct_len - 1];
    if (pad == 0 || pad > 16) return false;
    for (size_t i = ct_len - pad; i < ct_len; i++) {
        if ((uint8_t)out[i] != pad) return false;
    }
    out[ct_len - pad] = '\0';
    return true;
}
