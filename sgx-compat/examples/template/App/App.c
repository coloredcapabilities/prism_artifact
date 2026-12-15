/*
 * App.c — Host application that loads and calls the enclave.
 */

#include <stdio.h>
#include <string.h>
#include "sgx_urts.h"
#include "Enclave_u.h"

/* OCALL implementations (called by enclave via generated stubs) */
void print_message(const char *str)
{
    printf("[enclave] %s\n", str);
}

int main(int argc, char *argv[])
{
    const char *enclave_path = (argc > 1) ? argv[1] : "./enclave.so";

    sgx_enclave_id_t eid;
    sgx_launch_token_t token = {0};
    int updated = 0;

    sgx_status_t ret = sgx_create_enclave(enclave_path, 0,
        &token, &updated, &eid, NULL);
    if (ret != SGX_SUCCESS) {
        fprintf(stderr, "Failed to create enclave: %d\n", ret);
        return 1;
    }

    printf("Enclave created (eid=%lu)\n", (unsigned long)eid);

    /* Call into the enclave */
    uint8_t data[] = "Hello from host!";
    my_ecall(eid, data, sizeof(data));

    sgx_destroy_enclave(eid);
    printf("Enclave destroyed\n");
    return 0;
}
