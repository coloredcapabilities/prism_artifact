/*
 * App.c — fault-handler validation host.
 *
 * Validates the HMM synchronous-fault path (tee_enclave_fault):
 *   [1] ecall_benign  -> expect SGX_SUCCESS          (control: clean ecall)
 *   [2] ecall_fault   -> expect SGX_ERROR_ENCLAVE_LOST (in-enclave CHERI fault
 *                        caught by the HMM, scrubbed, returned as FAULT)
 *   [3] ecall_benign  -> expect SGX_SUCCESS          (enclave still usable
 *                        after a caught fault: CAM re-activates on re-entry)
 *
 * A clean host process (no SIGPROT/crash) plus the exact status codes above
 * is the evidence that the fault was contained by the HMM rather than
 * escaping to the untrusted host.
 */

#include <stdio.h>
#include "sgx_urts.h"
#include "sgx_error.h"
#include "Enclave_u.h"
#include <sys/mman.h>
#include "ecall_table.h"   /* __prism_enclaves: enclave mapping base/size */

void print_message(const char *str)
{
    printf("[enclave] %s\n", str);
}

static const char *st(sgx_status_t s)
{
    switch (s) {
    case SGX_SUCCESS:            return "SGX_SUCCESS";
    case SGX_ERROR_ENCLAVE_LOST: return "SGX_ERROR_ENCLAVE_LOST (fault caught)";
    default:                     return "other";
    }
}

int main(int argc, char *argv[])
{
    const char *enclave_path = (argc > 1) ? argv[1] : "./enclave.so";

    sgx_enclave_id_t eid;
    sgx_launch_token_t token = {0};
    int updated = 0;
    int pass = 1;

    sgx_status_t ret = sgx_create_enclave(enclave_path, 0,
        &token, &updated, &eid, NULL);
    if (ret != SGX_SUCCESS) {
        fprintf(stderr, "Failed to create enclave: %d\n", ret);
        return 1;
    }
    printf("Enclave created (eid=%lu)\n\n", (unsigned long)eid);

    printf("[1] ecall_benign (expect SGX_SUCCESS)\n");
    ret = ecall_benign(eid);
    printf("    -> %s (0x%x)\n", st(ret), ret);
    if (ret != SGX_SUCCESS) { pass = 0; printf("    FAIL\n"); } else printf("    PASS\n");

    printf("\n[2] ecall_fault (expect ENCLAVE_LOST = fault caught by HMM)\n");
    ret = ecall_fault(eid);
    printf("    -> %s (0x%x)\n", st(ret), ret);
    if (ret != SGX_ERROR_ENCLAVE_LOST) { pass = 0; printf("    FAIL (fault not caught as expected)\n"); }
    else printf("    PASS (in-enclave fault contained, host survived)\n");

    printf("\n[3] ecall_benign again (expect SGX_SUCCESS = enclave reusable)\n");
    ret = ecall_benign(eid);
    printf("    -> %s (0x%x)\n", st(ret), ret);
    if (ret != SGX_SUCCESS) { pass = 0; printf("    FAIL\n"); } else printf("    PASS\n");

    /* [4]-[6] Controlled-channel probe: the (untrusted) host unmaps one
     * enclave page and makes the enclave touch it. The resulting page fault
     * must be intercepted by the HMM (-> ENCLAVE_LOST), never reach the
     * kernel's page-fault handler (-> SIGSEGV / process death). */
    {
        struct enclave_state *es = NULL;
        for (int i = 0; i < MAX_ENCLAVES; i++)
            if (__prism_enclaves[i].active && __prism_enclaves[i].otype == eid)
                es = &__prism_enclaves[i];
        if (!es) { printf("cannot find enclave state\n"); pass = 0; }
        else {
            size_t off = es->mmap_size / 2;           /* a heap page */
            printf("\n[4] ecall_touch(off=0x%zx) before unmap (expect SGX_SUCCESS)\n", off);
            ret = ecall_touch(eid, off);
            printf("    -> %s (0x%x)\n", st(ret), ret);
            if (ret != SGX_SUCCESS) { pass = 0; printf("    FAIL\n"); } else printf("    PASS\n");

            /* Revoke the PTE the way a controlled-channel attacker would (clear
             * access permissions / present bit) rather than munmap: punching a
             * hole in the enclave reservation trips a CheriBSD vm_map
             * reservation panic on the later full munmap in destroy. */
            char *page = (char *)es->mmap_base + off;
            int r = mprotect(page, 4096, PROT_NONE);
            printf("\n[5] host mprotect(enclave page %p, PROT_NONE) -> %d; ecall_touch (expect ENCLAVE_LOST = page fault caught by HMM)\n", (void *)page, r);
            ret = ecall_touch(eid, off);
            printf("    -> %s (0x%x)\n", st(ret), ret);
            if (ret != SGX_ERROR_ENCLAVE_LOST) { pass = 0; printf("    FAIL (OS-induced page fault not contained)\n"); }
            else printf("    PASS (OS-induced page fault contained by HMM, host survived)\n");

            /* Restoring the protection does not reinstall the PTE: the kernel
             * would normally do that lazily on the next page fault, but enclave
             * page faults are terminal and never reach the kernel. The revoked
             * page therefore stays inaccessible to the enclave (fail-closed), so
             * the OS cannot re-arm the probe within the same enclave lifetime. */
            r = mprotect(page, 4096, PROT_READ | PROT_WRITE);
            printf("\n[6] host restores protection (mprotect RW -> %d); ecall_touch (expect ENCLAVE_LOST: revoked PTE is not lazily refilled)\n", r);
            ret = ecall_touch(eid, off);
            printf("    -> %s (0x%x)\n", st(ret), ret);
            if (ret != SGX_ERROR_ENCLAVE_LOST) { pass = 0; printf("    FAIL (unexpected)\n"); }
            else printf("    PASS (page stays revoked until the OS remaps it explicitly)\n");

            printf("\n[7] ecall_benign again (expect SGX_SUCCESS)\n");
            ret = ecall_benign(eid);
            printf("    -> %s (0x%x)\n", st(ret), ret);
            if (ret != SGX_SUCCESS) { pass = 0; printf("    FAIL\n"); } else printf("    PASS\n");
        }
    }

    sgx_destroy_enclave(eid);
    printf("\nEnclave destroyed\n");
    printf("=== %s ===\n", pass ? "ALL PASS" : "FAILURE");
    return pass ? 0 : 1;
}
