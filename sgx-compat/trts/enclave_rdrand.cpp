#include <stdint.h>
#include <stddef.h>
#include "sgx_error.h"

#ifdef __cplusplus
extern "C" {
#endif

static uint64_t rng_state = 0x12345678DEADBEEF;

static uint64_t xorshift64(void)
{
    uint64_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    rng_state = x;
    return x;
}

void arc4random_buf(void *buf, size_t n)
{
    uint8_t *p = (uint8_t *)buf;
    while (n >= 8) {
        uint64_t v = xorshift64();
        for (int i = 0; i < 8; i++)
            p[i] = (uint8_t)(v >> (i * 8));
        p += 8;
        n -= 8;
    }
    if (n > 0) {
        uint64_t v = xorshift64();
        for (size_t i = 0; i < n; i++)
            p[i] = (uint8_t)(v >> (i * 8));
    }
}

sgx_status_t sgx_read_rand(uint8_t *buf, size_t size)
{
    if (buf == nullptr || size == 0 || size > UINT32_MAX)
        return SGX_ERROR_INVALID_PARAMETER;

    arc4random_buf(buf, size);

    return SGX_SUCCESS;
}

#ifdef __cplusplus
}
#endif
