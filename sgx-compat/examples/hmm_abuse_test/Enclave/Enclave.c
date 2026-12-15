/*
 * Enclave.c — HMM robustness test enclave.
 *
 * ecall_benign runs a harmless computation and returns.
 */

#include <stdint.h>
#include <stddef.h>
#include "Enclave_t.h"

void ecall_benign(void)
{
    volatile unsigned long acc = 0;
    for (unsigned long i = 0; i < 1000; i++)
        acc += i;
    (void)acc;
    print_message("benign ecall completed");
}
