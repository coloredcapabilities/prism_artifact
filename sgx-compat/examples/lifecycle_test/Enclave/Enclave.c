/*
 * Enclave.c — Lifecycle test enclave.
 *
 * Implements two ECALLs:
 *   - ecall_spin: runs for ~500ms with periodic OCALLs
 *   - ecall_simple: returns immediately
 */

#include <stdint.h>
#include <stddef.h>
#include "Enclave_t.h"

/* Simple time counter using a compute loop */
static uint64_t busy_wait_ms(uint64_t target_ms)
{
    /* Calibration: ~100K iterations per ms (rough estimate) */
    uint64_t total = 0;
    for (uint64_t ms = 0; ms < target_ms; ms++) {
        for (uint64_t i = 0; i < 100000; i++) {
            total += i ^ 0xdeadbeef;
        }
    }
    return total;
}

void ecall_spin(uint64_t *elapsed_ms)
{
    uint64_t total_ms = 0;
    /* Loop for ~500ms with periodic OCALLs (every ~100ms) */
    for (int round = 0; round < 5; round++) {
        busy_wait_ms(100);
        total_ms += 100;
        ocall_sleep_ms(1);  /* minimal OCALL to exercise OCALL path */
    }
    if (elapsed_ms)
        *elapsed_ms = total_ms;
}

void ecall_simple(void)
{
    /* Minimal ECALL for quick testing */
}
