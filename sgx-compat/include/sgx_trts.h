/*
 * sgx_trts.h — Trusted runtime (PRISM compatibility layer)
 *
 * Functions available inside the enclave.
 */
#ifndef _SGX_TRTS_H_
#define _SGX_TRTS_H_

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Address-range checks against this enclave's mapping (the CAM region
 * recovered from the data capability). The generated ECALL dispatcher uses
 * sgx_is_outside_enclave on every host buffer before touching it. */
int sgx_is_within_enclave(const void *addr, size_t size);
int sgx_is_outside_enclave(const void *addr, size_t size);

/* Random bytes from the hardware entropy source (trts/enclave_rdrand.cpp), as in the SDK. */
#include <stdint.h>
#include "sgx_error.h"
sgx_status_t sgx_read_rand(uint8_t *buf, size_t size);

#ifdef __cplusplus
}
#endif

#endif /* _SGX_TRTS_H_ */
