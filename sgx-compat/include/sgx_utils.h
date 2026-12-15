/* PRISM SGX-compatible runtime: SGX SDK report/attestation helper header.
 * Local attestation (sgx_create_report / sgx_verify_report) is not provided:
 * PRISM attests through the HMM's signed report (see sgx_urts.h). The header
 * exists so that enclave sources which include it compile unchanged. */
#ifndef _SGX_UTILS_H_
#define _SGX_UTILS_H_
#include <stdint.h>
#include "sgx_error.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct _target_info_t { uint8_t reserved[512]; } sgx_target_info_t;
typedef struct _report_data_t { uint8_t d[64]; } sgx_report_data_t;
typedef struct _report_t { uint8_t reserved[432]; } sgx_report_t;
__attribute__((unavailable("PRISM: SGX local attestation reports are not provided by this runtime")))
sgx_status_t sgx_create_report(const sgx_target_info_t *target_info, const sgx_report_data_t *report_data, sgx_report_t *report);
__attribute__((unavailable("PRISM: SGX local attestation reports are not provided by this runtime")))
sgx_status_t sgx_verify_report(const sgx_report_t *report);
#ifdef __cplusplus
}
#endif
#endif
