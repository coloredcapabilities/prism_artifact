/*
 * Enclave.c — Your enclave logic here.
 *
 * This code runs inside the TEE with hardware isolation.
 * Available: malloc/free/calloc/realloc, fabs/sqrt/pow
 * OCALLs: call out to host via generated stubs (Enclave_t.h)
 */

#include <stdint.h>
#include <stddef.h>
#include "Enclave_t.h"
#include "enclave_malloc.h"

void my_ecall(uint8_t *data, size_t data_sz)
{
    /* Example: process data inside the enclave */
    uint8_t *buf = malloc(data_sz);
    if (!buf) {
        print_message("malloc failed");
        return;
    }

    for (size_t i = 0; i < data_sz; i++)
        buf[i] = data[i] ^ 0x42;

    print_message("processed data inside enclave");

    free(buf);
}
