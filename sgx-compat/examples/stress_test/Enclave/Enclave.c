/*
 * Enclave.c — Stress test enclave logic.
 *
 * Implements:
 *   - ecall_noop: empty call (control/latency baseline)
 *   - ecall_compute: deterministic CPU-bound loop
 *   - ecall_ocall_storm: rapid OCALL round trips
 *   - ecall_malloc_churn: heap allocation/deallocation with pattern checks
 */

#include <stdint.h>
#include <stddef.h>
#include "Enclave_t.h"
#include "enclave_malloc.h"
#include "stress_fn.h"

void ecall_noop(void)
{
    /* Minimal ECALL — overhead baseline. */
}

void ecall_compute(uint64_t iters, uint64_t seed, uint64_t *result)
{
    *result = stress_compute(seed, iters);
}

void ecall_ocall_storm(uint64_t n, uint64_t *mismatches)
{
    uint64_t bad = 0;
    for (uint64_t i = 0; i < n; i++) {
        uint64_t v = i * 0x9e3779b97f4a7c15ULL;
        uint64_t r = 0;
        ocall_ping(v, &r);  /* Expect r = v ^ 0x5a5a5a5a5a5a5a5a */
        if (r != (v ^ 0x5a5a5a5a5a5a5a5aULL))
            bad++;
    }
    *mismatches = bad;
}

/* Simple malloc-churn test: allocate varying-size buffers, fill with pattern,
 * verify before free. Keeps at most 32 live allocations. */
#define MAX_LIVE 32
#define MIN_SIZE 16
#define MAX_SIZE 4096

void ecall_malloc_churn(uint64_t n, uint64_t *bad)
{
    uint64_t corruptions = 0;
    void *bufs[MAX_LIVE] = {0};
    uint64_t sizes[MAX_LIVE] = {0};
    uint64_t patterns[MAX_LIVE] = {0};

    for (uint64_t round = 0; round < n; round++) {
        /* Pick a slot to allocate/free */
        uint64_t slot = round % MAX_LIVE;

        /* Free existing allocation if any */
        if (bufs[slot]) {
            /* Verify pattern before freeing */
            volatile uint8_t *p = (volatile uint8_t *)bufs[slot];
            uint8_t expected = (uint8_t)(patterns[slot] & 0xff);
            for (uint64_t i = 0; i < sizes[slot]; i++) {
                if (p[i] != expected) {
                    corruptions++;
                    break;
                }
            }
            free(bufs[slot]);
            bufs[slot] = NULL;
        }

        /* Allocate new buffer with size derived from round */
        uint64_t size = MIN_SIZE + (round * 97) % (MAX_SIZE - MIN_SIZE);
        bufs[slot] = malloc(size);
        if (!bufs[slot]) {
            /* Out of memory — not a corruption, just stop this slot */
            continue;
        }
        sizes[slot] = size;
        patterns[slot] = round;

        /* Fill with pattern */
        volatile uint8_t *p = (volatile uint8_t *)bufs[slot];
        uint8_t fill = (uint8_t)(round & 0xff);
        for (uint64_t i = 0; i < size; i++) {
            p[i] = fill;
        }
    }

    /* Clean up remaining allocations and verify */
    for (int i = 0; i < MAX_LIVE; i++) {
        if (bufs[i]) {
            volatile uint8_t *p = (volatile uint8_t *)bufs[i];
            uint8_t expected = (uint8_t)(patterns[i] & 0xff);
            for (uint64_t j = 0; j < sizes[i]; j++) {
                if (p[j] != expected) {
                    corruptions++;
                    break;
                }
            }
            free(bufs[i]);
        }
    }

    *bad = corruptions;
}
