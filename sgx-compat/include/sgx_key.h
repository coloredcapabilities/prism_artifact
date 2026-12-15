/* PRISM SGX-compatible runtime: SGX SDK key-request types. Only the type
 * definitions are provided (sgx_get_key is not implemented, see sgx_tseal.h). */
#ifndef _SGX_KEY_H_
#define _SGX_KEY_H_
#include <stdint.h>
#include "sgx_error.h"
#ifdef __cplusplus
extern "C" {
#endif
#define SGX_KEYSELECT_SEAL 0x0004
#define SGX_KEYPOLICY_MRENCLAVE 0x0001
#define SGX_KEYPOLICY_MRSIGNER  0x0002
typedef uint8_t sgx_key_128bit_t[16];
typedef uint16_t sgx_key_id_select_t;
typedef uint16_t sgx_key_policy_t;
typedef struct _key_request_t {
    sgx_key_id_select_t key_name;
    sgx_key_policy_t    key_policy;
    uint8_t             reserved[508];
} sgx_key_request_t;
__attribute__((unavailable("PRISM: SGX key derivation is not provided by this runtime")))
sgx_status_t sgx_get_key(const sgx_key_request_t *key_request, sgx_key_128bit_t *key);
#ifdef __cplusplus
}
#endif
#endif
