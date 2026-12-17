#pragma once
#include <stddef.h>
#include <openssl/evp.h>
/* Test-only adapter: exercise real SHA-256 without linking the embedded SDK. */
typedef struct { EVP_MD_CTX *ctx; } mbedtls_sha256_context;
static inline void mbedtls_sha256_init(mbedtls_sha256_context *c) {c->ctx = NULL;}
static inline void mbedtls_sha256_free(mbedtls_sha256_context *c) {EVP_MD_CTX_free(c->ctx); c->ctx = NULL;}
static inline int mbedtls_sha256_starts_ret(mbedtls_sha256_context *c, int is224) {
    if (is224 || !(c->ctx = EVP_MD_CTX_new())) return -1;
    return EVP_DigestInit_ex(c->ctx, EVP_sha256(), NULL) == 1 ? 0 : -1;
}
static inline int mbedtls_sha256_update_ret(mbedtls_sha256_context *c, const unsigned char *b, size_t n) {
    return EVP_DigestUpdate(c->ctx, b, n) == 1 ? 0 : -1;
}
static inline int mbedtls_sha256_finish_ret(mbedtls_sha256_context *c, unsigned char out[32]) {
    unsigned n = 0;
    return EVP_DigestFinal_ex(c->ctx, out, &n) == 1 && n == 32 ? 0 : -1;
}
