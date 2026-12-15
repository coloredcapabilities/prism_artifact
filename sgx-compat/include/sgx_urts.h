/*
 * sgx_urts.h — Untrusted runtime (PRISM compatibility layer)
 */
#ifndef _SGX_URTS_H_
#define _SGX_URTS_H_

#include <stdint.h>
#include "sgx_error.h"
#include "sgx_eid.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef uint8_t sgx_launch_token_t[1024];

typedef struct {
    uint64_t flags;
} sgx_misc_attribute_t;

sgx_status_t sgx_create_enclave(
    const char *file_name,
    int debug,
    sgx_launch_token_t *launch_token,
    int *launch_token_updated,
    sgx_enclave_id_t *enclave_id,
    sgx_misc_attribute_t *misc_attr
);

sgx_status_t sgx_destroy_enclave(sgx_enclave_id_t enclave_id);

sgx_status_t sgx_ecall(sgx_enclave_id_t eid, void *ecall_args);

#ifdef __cplusplus
}
#endif

#endif /* _SGX_URTS_H_ */
