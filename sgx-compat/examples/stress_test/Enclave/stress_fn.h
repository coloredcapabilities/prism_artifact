/* stress_fn.h — Shared deterministic compute function for host/enclave verification. */
#ifndef _STRESS_FN_H_
#define _STRESS_FN_H_

#include <stdint.h>

/* Deterministic 64-bit xorshift-LCG hybrid: runs `iters` steps from `seed`.
 * Both host and enclave compute this independently and compare results. */
static inline uint64_t stress_compute(uint64_t seed, uint64_t iters)
{
    uint64_t state = seed;
    for (uint64_t i = 0; i < iters; i++) {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        state = state * 0x9e3779b97f4a7c15ULL + 0xdeadbeefULL;
    }
    return state;
}

#endif /* _STRESS_FN_H_ */
