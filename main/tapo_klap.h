// KLAP, the local protocol of TP-Link Tapo devices (P100 and similar), as
// implemented by the open-source python-kasa library (KlapTransportV2). It is
// reverse-engineered: TP-Link does not document it and has changed it before.
// Newer firmware on some devices (P110 1.4.x, late 2025 onwards) switched to
// a different protocol, "TPAP", which this does NOT implement.
//
// This file is only the cryptography (mbedtls, no ESP-IDF networking), so it
// can be tested on a PC against an independent Python implementation. The HTTP
// exchange is in tapo.c.
//
// Exchange:
//  1. POST /app/handshake1, body = 16 random bytes (local seed). Reply: 16
//     bytes remote seed + 32 bytes SHA256(local + remote + auth_hash), and a
//     TP_SESSIONID cookie. A hash mismatch means wrong email or password.
//  2. POST /app/handshake2, body = SHA256(remote + local + auth_hash). 200 = ok.
//  3. POST /app/request?seq=N, body = signature(32) + AES-128-CBC(JSON).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define KLAP_SEED_LEN 16
#define KLAP_HASH_LEN 32

// auth_hash = SHA256(SHA1(username) + SHA1(password)). The username is the
// TP-Link account email, case-sensitive.
void klap_auth_hash(const char *user, const char *pass, uint8_t out[KLAP_HASH_LEN]);

// Expected handshake1 server hash, and the handshake2 payload.
void klap_hs1_hash(const uint8_t local[KLAP_SEED_LEN], const uint8_t remote[KLAP_SEED_LEN],
                   const uint8_t auth[KLAP_HASH_LEN], uint8_t out[KLAP_HASH_LEN]);
void klap_hs2_hash(const uint8_t local[KLAP_SEED_LEN], const uint8_t remote[KLAP_SEED_LEN],
                   const uint8_t auth[KLAP_HASH_LEN], uint8_t out[KLAP_HASH_LEN]);

typedef struct {
    uint8_t key[16];
    uint8_t iv[12];
    uint8_t sig[28];
    int32_t seq;
} klap_session_t;

void klap_session_init(klap_session_t *s, const uint8_t local[KLAP_SEED_LEN],
                       const uint8_t remote[KLAP_SEED_LEN], const uint8_t auth[KLAP_HASH_LEN]);

// Bytes needed to encrypt `len` bytes of JSON (signature + padded ciphertext).
size_t klap_encrypted_len(size_t len);

// Increments s->seq and encrypts `msg`. `out` must hold klap_encrypted_len().
// Returns the number of bytes written, or 0 on error. The seq to put in the
// URL is s->seq after the call.
size_t klap_encrypt(klap_session_t *s, const char *msg, size_t len, uint8_t *out, size_t cap);

// Decrypts a reply to the request made with the current s->seq. Writes a
// NUL-terminated string. Returns false on a malformed reply or bad padding.
bool klap_decrypt(const klap_session_t *s, const uint8_t *in, size_t len,
                  char *out, size_t cap);
