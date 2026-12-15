/* PRISM SGX-compatible runtime: SGX SDK sealing API header.
 * Data sealing (sgx_seal_data / sgx_unseal_data) is not implemented by this
 * runtime: PRISM has no per-enclave sealing key derivation yet. The header
 * exists so that enclave sources which include it compile unchanged; calling
 * the functions is a compile-time error with this message. */
#ifndef _SGX_TSEAL_H_
#define _SGX_TSEAL_H_
#include <stdint.h>
#include <stddef.h>
#include "sgx_error.h"
#include "sgx_key.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct _sealed_data_t {
    uint8_t  reserved[560];     /* key_request, plain_text_offset, payload_size, mac ... (SDK layout, 560 bytes) */
    uint8_t  aes_data[];
} sgx_sealed_data_t;
#define PRISM_SEALING_UNAVAILABLE __attribute__((unavailable("PRISM: SGX data sealing is not provided by this runtime")))
PRISM_SEALING_UNAVAILABLE uint32_t sgx_calc_sealed_data_size(const uint32_t add_mac_txt_size, const uint32_t txt_encrypt_size);
PRISM_SEALING_UNAVAILABLE uint32_t sgx_get_add_mac_txt_len(const sgx_sealed_data_t *p_sealed_data);
PRISM_SEALING_UNAVAILABLE uint32_t sgx_get_encrypt_txt_len(const sgx_sealed_data_t *p_sealed_data);
PRISM_SEALING_UNAVAILABLE sgx_status_t sgx_seal_data(const uint32_t additional_MACtext_length, const uint8_t *p_additional_MACtext,
    const uint32_t text2encrypt_length, const uint8_t *p_text2encrypt, const uint32_t sealed_data_size, sgx_sealed_data_t *p_sealed_data);
PRISM_SEALING_UNAVAILABLE sgx_status_t sgx_unseal_data(const sgx_sealed_data_t *p_sealed_data, uint8_t *p_additional_MACtext,
    uint32_t *p_additional_MACtext_length, uint8_t *p_decrypted_text, uint32_t *p_decrypted_text_length);
#ifdef __cplusplus
}
#endif
#endif
