/*
 * Enclave.c — churn test enclave.
 *
 * Minimal ECALLs for lifecycle and attestation load testing.
 *   - my_ecall: simple presence check (triggers an OCALL)
 *   - checksum_ecall: computes a checksum of the input so the host can verify
 *     the enclave state is working correctly
 */

#include <stdint.h>
#include <stddef.h>
#include "Enclave_t.h"

void my_ecall(uint8_t *data, size_t data_sz)
{
    uint32_t sum = 0;
    for (size_t i = 0; i < data_sz; i++)
        sum += data[i];
    (void)sum;
    print_message("churn test enclave entered");
}

uint32_t checksum_ecall(uint8_t *data, size_t data_sz)
{
    uint32_t sum = 0;
    for (size_t i = 0; i < data_sz; i++)
        sum = (sum * 31) + data[i];
    return sum;
}
