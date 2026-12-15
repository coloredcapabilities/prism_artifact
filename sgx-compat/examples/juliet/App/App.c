/*
 * App.c — in-enclave Juliet CWE-416 driver (CWE-415 rows appear only if such cases were built in).
 *
 * For every linked test case, run the good (benign) and bad (vulnerable)
 * variant as ECALLs and score the outcome:
 *   bad  -> SGX_ERROR_ENCLAVE_LOST  = DETECTED (HMM caught the in-enclave
 *                                     UAF/double-free CHERI fault)
 *        -> SGX_SUCCESS             = MISSED   (ran without faulting)
 *   good -> SGX_SUCCESS             = CLEAN
 *        -> SGX_ERROR_ENCLAVE_LOST  = FALSE POSITIVE
 *
 * All cases run in one enclave instance: a caught fault deactivates the CAM
 * but leaves the enclave reusable (re-cinvoke re-activates), so no destroy /
 * color-retirement is needed. Prints a per-CWE confusion matrix.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sgx_urts.h"
#include "sgx_error.h"
#include "Enclave_u.h"

void print_message(const char *str) { (void)str; }

/* Host-side names-only table (generated); mirrors the enclave's case order. */
extern const char *const juliet_names[];
extern const int  juliet_names_count;

int main(int argc, char *argv[])
{
    const char *enclave_path = (argc > 1) ? argv[1] : "./juliet_enclave.so";
    /* Batch range: argv[2]=start, argv[3]=count (default: whole suite).
     * Lets the full 1157-case run be split across boots that each fit the
     * host's task window. Aggregate the per-batch matrices offline. */
    int start = (argc > 2) ? atoi(argv[2]) : 0;
    int count = (argc > 3) ? atoi(argv[3]) : -1;

    sgx_enclave_id_t eid;
    sgx_launch_token_t token = {0};
    int updated = 0;

    sgx_status_t ret = sgx_create_enclave(enclave_path, 0, &token, &updated, &eid, NULL);
    if (ret != SGX_SUCCESS) { fprintf(stderr, "create enclave failed: 0x%x\n", ret); return 1; }

    int n = 0;
    ecall_count(eid, &n);
    int end = (count < 0) ? n : start + count;
    if (end > n) end = n;
    if (start < 0) start = 0;
    printf("Juliet in-enclave run: cases [%d,%d) of %d\n\n", start, end, n);

    int b415_tot=0,b415_det=0,g415_tot=0,g415_cln=0;
    int b416_tot=0,b416_det=0,g416_tot=0,g416_cln=0;

    for (int i = start; i < end; i++) {
        const char *nm = juliet_names[i];
        int is415 = (strncmp(nm, "CWE415", 6) == 0);

        /* good then bad. No per-case reset: proven unnecessary (the earlier
         * false positives were harness-support gaps, not cross-case residue),
         * and dropping it ~halves the ECALL count for the large batches. */
        sgx_status_t sg = ecall_run_case(eid, i, 0);
        int g_clean = (sg == SGX_SUCCESS);
        sgx_status_t sb = ecall_run_case(eid, i, 1);
        int b_det = (sb == SGX_ERROR_ENCLAVE_LOST);

        if (is415) { g415_tot++; g415_cln+=g_clean; b415_tot++; b415_det+=b_det; }
        else       { g416_tot++; g416_cln+=g_clean; b416_tot++; b416_det+=b_det; }

        if (!b_det || !g_clean)
            printf("  [%3d] %-55s bad=%s good=%s\n", i, nm,
                   b_det ? "DET" : "MISS", g_clean ? "clean" : "FALSEPOS");
    }

    sgx_destroy_enclave(eid);

    printf("\n=== In-enclave Juliet detection matrix ===\n");
    printf("%-28s %-10s %-10s\n", "bad (vulnerable)", "detected", "total");
    if (b415_tot) printf("CWE-415 double-free          %-10d %-10d\n", b415_det, b415_tot);
    printf("CWE-416 use-after-free       %-10d %-10d\n", b416_det, b416_tot);
    if (b415_tot) printf("TOTAL                        %-10d %-10d\n", b415_det+b416_det, b415_tot+b416_tot);
    printf("\n%-28s %-10s %-10s\n", "good (benign)", "clean", "total");
    if (g415_tot) printf("CWE-415                      %-10d %-10d\n", g415_cln, g415_tot);
    printf("CWE-416                      %-10d %-10d\n", g416_cln, g416_tot);
    if (g415_tot) printf("TOTAL                        %-10d %-10d\n", g415_cln+g416_cln, g415_tot+g416_tot);

    int all_det = (b415_det+b416_det) == (b415_tot+b416_tot);
    int no_fp   = (g415_cln+g416_cln) == (g415_tot+g416_tot);
    printf("\n%s\n", (all_det && no_fp) ?
        "[OK] all bad cases detected, no false positives" :
        "[INFO] see per-case lines above for misses / false positives");
    return 0;
}
