/*
 * Enclave.c — host abuse test enclave.
 *
 * Simple enclave for testing host-side abuse cases.
 */

#include <stdint.h>
#include "Enclave_t.h"

void ecall_simple(void)
{
    /* Just return successfully */
}

void ecall_with_ocall(uint64_t value, uint64_t *out)
{
    uint64_t result = 0;
    ocall_ping(value, &result);
    /* The host handler returns value XOR 0xAAAAAAAAAAAAAAAA; hand it back so
     * the app can check the OCALL round trip was not corrupted by whatever
     * the host did while this ECALL was suspended. */
    if (out)
        *out = result;
}
