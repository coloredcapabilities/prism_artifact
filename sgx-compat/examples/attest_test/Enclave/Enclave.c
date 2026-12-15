/*
 * Enclave.c — attestation test enclave.
 *
 * The enclave itself does almost nothing: the test is about the report the
 * HMM signs for it. One ECALL shows the enclave is live and entered.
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
    print_message("attested enclave entered");
}
