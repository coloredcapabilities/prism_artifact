/*
 * App.c — Host application for PVT temporal safety test
 */

#include <stdio.h>
#include <string.h>
#include "sgx_urts.h"
#include "Enclave_u.h"

/* OCALL implementations */
void print_message(const char *str)
{
    printf("%s\n", str);
    fflush(stdout);
}

int main(int argc, char *argv[])
{
    const char *enclave_path = (argc > 1) ? argv[1] : "./enclave.so";

    sgx_enclave_id_t eid;
    sgx_launch_token_t token = {0};
    int updated = 0;

    printf("=== PVT Temporal Safety Test ===\n");
    printf("Loading enclave: %s\n", enclave_path);
    fflush(stdout);

    sgx_status_t ret = sgx_create_enclave(enclave_path, 0,
        &token, &updated, &eid, NULL);
    if (ret != SGX_SUCCESS) {
        fprintf(stderr, "Failed to create enclave: %d\n", ret);
        return 1;
    }

    printf("Enclave created (eid=%lu)\n", (unsigned long)eid);
    printf("Calling ecall_pvt_test...\n");
    fflush(stdout);

    ecall_ccsettype_probe(eid);
    ecall_size_sweep(eid);
    ecall_t6_test(eid);
    ecall_cap_intr_test(eid);
    ecall_pvt_test(eid);

    printf("\n=== pvt_test complete ===\n");
    fflush(stdout);

    sgx_destroy_enclave(eid);
    return 0;
}
