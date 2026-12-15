/*
 * sgx_error.h — SGX error codes (PRISM compatibility layer)
 */
#ifndef _SGX_ERROR_H_
#define _SGX_ERROR_H_

typedef enum {
    SGX_SUCCESS                 = 0x0000,
    SGX_ERROR_UNEXPECTED        = 0x0001,
    SGX_ERROR_INVALID_PARAMETER = 0x0002,
    SGX_ERROR_OUT_OF_MEMORY     = 0x0003,
    SGX_ERROR_ENCLAVE_LOST      = 0x0004,
    SGX_ERROR_ENCLAVE_FILE_ACCESS = 0x0005,
    SGX_ERROR_INVALID_ENCLAVE   = 0x0006,
    /* Never produced by this runtime; declared (with Intel's values) so the
     * applications' error-message tables compile. */
    SGX_ERROR_INVALID_ENCLAVE_ID = 0x1002,
    SGX_ERROR_INVALID_SIGNATURE = 0x1003,
    SGX_ERROR_OUT_OF_EPC = 0x1004,
    SGX_ERROR_NO_DEVICE = 0x1005,
    SGX_ERROR_MEMORY_MAP_CONFLICT = 0x1007,
    SGX_ERROR_INVALID_METADATA = 0x1009,
    SGX_ERROR_DEVICE_BUSY = 0x100c,
    SGX_ERROR_INVALID_VERSION = 0x100d,
    SGX_ERROR_INVALID_ATTRIBUTE = 0x100e,
    /* Intel SGX values, returned by the trusted side's ECALL dispatcher and
     * the urts entry loop. */
    SGX_ERROR_INVALID_FUNCTION  = 0x1001,  /* ECALL id not in the EDL */
    SGX_ERROR_ENCLAVE_CRASHED   = 0x1006   /* enclave called abort() */
} sgx_status_t;

/* Intel's debug flag for sgx_create_enclave's `debug` argument (ignored by
 * this runtime). Not a status code. */
#define SGX_DEBUG_FLAG 1

#endif /* _SGX_ERROR_H_ */
