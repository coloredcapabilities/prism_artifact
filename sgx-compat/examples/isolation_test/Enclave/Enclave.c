/* Enclave.c — isolation negative tests, enclave side. */
#include <stdint.h>
#include <stddef.h>
#include "Enclave_t.h"
#include "enclave_malloc.h"

#define SECRET_LEN 64
static uint8_t secret[SECRET_LEN];

void ecall_set_secret(void *leaked_slot)
{
    for (int i = 0; i < SECRET_LEN; i++)
        secret[i] = (uint8_t)(0xA5 ^ i);
    /* Deliberately leak a capability to enclave memory to the host. It carries
     * this enclave's hue, so outside the enclave it must be unusable. */
    *(void **)leaked_slot = (void *)secret;   /* store the hue capability into the host's slot */
    print_message("secret written, hue capability handed to host");
}

uint8_t ecall_read_host(const uint8_t *p)
{
    /* p is whatever the host passed (a host capability). If it points into
     * another enclave's region the HAM must deny this load. */
    return *(volatile const uint8_t *)p;
}

int ecall_check_secret(void)
{
    for (int i = 0; i < SECRET_LEN; i++)
        if (secret[i] != (uint8_t)(0xA5 ^ i))
            return 0;
    return 1;
}
