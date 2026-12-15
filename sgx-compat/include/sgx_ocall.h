/*
 * sgx_ocall.h — OCALL shared buffer definition (PRISM SGX compat).
 *
 * Used by both host (untrusted) and enclave (trusted) sides.
 * The buffer lives in HOST memory. An unsealed host capability to it is
 * passed to the enclave via the ecall_args struct. Host memory is outside
 * every CAM region, so the HAM lets the enclave read and write it through
 * that capability (the hue check only guards addresses inside a region).
 */
#ifndef _SGX_OCALL_H_
#define _SGX_OCALL_H_

#include <stdint.h>
#include <stddef.h>

#define OCALL_BUF_DATA_SIZE (256 * 1024)

typedef struct {
    uint64_t ocall_id;
    uint64_t ocall_ret;
    uint8_t  ocall_data[OCALL_BUF_DATA_SIZE];
} ocall_buf_t;

#endif /* _SGX_OCALL_H_ */
