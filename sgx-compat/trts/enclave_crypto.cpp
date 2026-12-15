/*
 * enclave_crypto.cpp — SGX crypto API shims for PRISM RISC-V purecap
 *
 * Implements sgx_sha256_* and sgx_hmac_sha256_msg using FreeBSD libmd (sha256.h)
 * All operations are self-contained — no external library calls.
 */

#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <sha256.h>
#include "sgx_error.h"

#define SGX_SHA256_HASH_SIZE 32

typedef uint8_t sgx_sha256_hash_t[SGX_SHA256_HASH_SIZE];
typedef void*   sgx_sha256_state_handle_t;

#ifdef __cplusplus
extern "C" {
#endif

/* ---- SHA256 ---- */

sgx_status_t sgx_sha256_init(sgx_sha256_state_handle_t *handle)
{
    if (handle == nullptr)
        return SGX_ERROR_INVALID_PARAMETER;

    SHA256_CTX *ctx = (SHA256_CTX *)malloc(sizeof(SHA256_CTX));
    if (ctx == nullptr)
        return SGX_ERROR_OUT_OF_MEMORY;

    SHA256_Init(ctx);
    *handle = ctx;
    return SGX_SUCCESS;
}

sgx_status_t sgx_sha256_update(const uint8_t *data, uint32_t len,
                                sgx_sha256_state_handle_t handle)
{
    if (data == nullptr || handle == nullptr)
        return SGX_ERROR_INVALID_PARAMETER;

    SHA256_Update((SHA256_CTX *)handle, data, len);
    return SGX_SUCCESS;
}

sgx_status_t sgx_sha256_get_hash(sgx_sha256_state_handle_t handle,
                                  sgx_sha256_hash_t *hash)
{
    if (handle == nullptr || hash == nullptr)
        return SGX_ERROR_INVALID_PARAMETER;

    /* Use a copy so the context remains usable after get_hash */
    SHA256_CTX ctx_copy = *(SHA256_CTX *)handle;
    SHA256_Final((unsigned char *)hash, &ctx_copy);
    return SGX_SUCCESS;
}

sgx_status_t sgx_sha256_close(sgx_sha256_state_handle_t handle)
{
    if (handle == nullptr)
        return SGX_ERROR_INVALID_PARAMETER;

    memset(handle, 0, sizeof(SHA256_CTX));
    free(handle);
    return SGX_SUCCESS;
}

/* ---- HMAC-SHA256 (self-contained, uses libmd SHA256, no heap) ---- */

#define HMAC_BLOCK_SIZE 64

sgx_status_t sgx_hmac_sha256_msg(const uint8_t *key,    uint32_t key_len,
                                  const uint8_t *data,   uint32_t data_len,
                                  uint8_t       *mac,    uint32_t mac_len)
{
    if (key == nullptr || data == nullptr || mac == nullptr)
        return SGX_ERROR_INVALID_PARAMETER;
    if (mac_len < SGX_SHA256_HASH_SIZE)
        return SGX_ERROR_INVALID_PARAMETER;

    uint8_t k_block[HMAC_BLOCK_SIZE];
    uint8_t ipad[HMAC_BLOCK_SIZE];
    uint8_t opad[HMAC_BLOCK_SIZE];
    uint8_t inner_hash[SGX_SHA256_HASH_SIZE];
    SHA256_CTX ctx;

    if (key_len > HMAC_BLOCK_SIZE) {
        SHA256_Init(&ctx);
        SHA256_Update(&ctx, key, key_len);
        SHA256_Final(k_block, &ctx);
        memset(k_block + SGX_SHA256_HASH_SIZE, 0,
               HMAC_BLOCK_SIZE - SGX_SHA256_HASH_SIZE);
    } else {
        memcpy(k_block, key, key_len);
        if (key_len < HMAC_BLOCK_SIZE)
            memset(k_block + key_len, 0, HMAC_BLOCK_SIZE - key_len);
    }

    for (int i = 0; i < HMAC_BLOCK_SIZE; i++) {
        ipad[i] = k_block[i] ^ 0x36;
        opad[i] = k_block[i] ^ 0x5c;
    }

    SHA256_Init(&ctx);
    SHA256_Update(&ctx, ipad, HMAC_BLOCK_SIZE);
    SHA256_Update(&ctx, data, data_len);
    SHA256_Final(inner_hash, &ctx);

    SHA256_Init(&ctx);
    SHA256_Update(&ctx, opad, HMAC_BLOCK_SIZE);
    SHA256_Update(&ctx, inner_hash, SGX_SHA256_HASH_SIZE);
    SHA256_Final(mac, &ctx);

    return SGX_SUCCESS;
}

#ifdef __cplusplus
}
#endif
