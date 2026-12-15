/*
 * ecall_table.h — Internal enclave state for SGX compat layer.
 */
#ifndef _ECALL_TABLE_H_
#define _ECALL_TABLE_H_

#include <stdint.h>

#define MAX_ENCLAVES 16
#define TEE_MEASUREMENT_SZ 32
#define TEE_ATTEST_SIG_SZ  64
#define TEE_ATTEST_KEY_SZ  32

struct enclave_state {
    int      active;
    int      fd;
    void    *mmap_base;
    size_t   mmap_size;
    uint64_t otype;
    void    *code_cap;
    void    *data_cap;
    uint8_t  measurement[TEE_MEASUREMENT_SZ];
    uint8_t  attest_pubkey[TEE_ATTEST_KEY_SZ];  /* HMM Ed25519 public key */
};

extern struct enclave_state __prism_enclaves[MAX_ENCLAVES];
extern void *__prism_ecall_args;

/* Diagnostics: number of asynchronous enclave exits (timer/IPI interrupts
 * checkpointed by the HMM) that the ECALL loop re-entered, and number of
 * OCALLs dispatched. Read-only for applications (stress tests report them). */
extern unsigned long __prism_intr_resumes;
extern unsigned long __prism_ocalls;
/* Number of ECALLs terminated by an in-enclave fault (SGX_ERROR_ENCLAVE_LOST)
 * or by abort() (SGX_ERROR_ENCLAVE_CRASHED), and the diagnostic word of the
 * most recent one: for a fault the RISC-V mcause the HMM reports in a1
 * (0x1c = CHERI exception, 5/7 = HAM denial, 13/15 = page fault), for an
 * abort the raw a0 (0xDEAD<<48 | caller address). */
extern unsigned long __prism_faults;
extern unsigned long __prism_last_fault_cause;

#endif /* _ECALL_TABLE_H_ */
