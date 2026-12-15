/*
 * App.c — churn test (enclave lifecycle and attestation load).
 *
 * Tests the hardware-enforced uniqueness of enclave otypes (colours) and their
 * temporal safety: once destroyed, an enclave's sealed capabilities and otype
 * become permanently unusable. Three phases:
 *
 * Phase 1 "lifecycle churn" (6 colours): create 3 enclaves in turn, ECALL each,
 *   destroy in LIFO order; create 3 more, destroy in FIFO order. Checks: every
 *   create succeeds; otypes strictly increasing; each ECALL returns correct
 *   checksum; after each destroy the remaining enclaves still work.
 *
 * Phase 2 "attestation under load" (1 colour): one enclave, 500 (--reports N) GEN_ATT reports
 *   with fresh random challenges. Prints the first 3 reports in full (same
 *   format as attest_test) plus the create-time measurement. Checks: all
 *   succeed, measurement/hmm_measurement identical in all, no two signatures
 *   equal (stores 64-bit hash of each sig), elapsed time printed as reports/s.
 *
 * Phase 3 "stale state" (1 colour): destroy the phase-2 enclave after saving its
 *   caps; create a new one; GEN_ATT with the old otype on the new fd → EINVAL;
 *   cinvoke with the stale caps → caught signal (SIGPROT/SIGBUS); the new
 *   enclave still works; destroy it.
 *
 * Optional mode `--exhaust`: create (and keep) enclaves until creation fails;
 *   print colours exhausted count, check the failure is a clean error (not a
 *   crash), destroy all, verify a create now still fails (colours never return).
 *   This mode ends the boot's colour budget — NOT used by the default run script.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <signal.h>
#include <setjmp.h>
#include <time.h>
#include <sys/ioctl.h>
#include <sys/ioccom.h>
#include "sgx_urts.h"
#include "sgx_error.h"
#include "Enclave_u.h"
#include "ecall_table.h"

#ifndef SIGPROT
#define SIGPROT 34
#endif

/* Mirrors struct tee_att_report in the kernel's tee_ioctl.h. */
struct tee_att_report {
    uint64_t tar_otype;
    uint8_t  tar_attest_chal[TEE_MEASUREMENT_SZ];
    uint8_t  tar_measurement[TEE_MEASUREMENT_SZ];
    uint8_t  tar_bbl_measurement[TEE_MEASUREMENT_SZ];
    uint8_t  tar_attest_sig[TEE_ATTEST_SIG_SZ];
};
#define TEE_IOC_MAGIC     'T'
#define TEE_IOCTL_GEN_ATT _IOWR(TEE_IOC_MAGIC, 1, struct tee_att_report)

/* External cinvoke function for direct enclave entry */
extern uint64_t tee_cinvoke_ecall(void *code_cap, void *data_cap, void *ecall_args);
extern uint64_t __prism_last_a1;
static int n_reports = 500;   /* --reports N */

static int n_pass, n_fail;

static void check(const char *what, int ok)
{
    printf("    %s : %s\n", what, ok ? "PASS" : "FAIL");
    if (ok) n_pass++; else n_fail++;
}

static void hex_line(const char *key, const uint8_t *b, size_t n)
{
    printf("ATTEST %s=", key);
    for (size_t i = 0; i < n; i++)
        printf("%02x", b[i]);
    printf("\n");
}

static int is_zero(const uint8_t *b, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (b[i]) return 0;
    return 1;
}

static uint64_t hash_sig(const uint8_t *sig)
{
    uint64_t h = 0;
    for (int i = 0; i < TEE_ATTEST_SIG_SZ; i++)
        h = h * 31 + sig[i];
    return h;
}

/* OCALL used by the enclave */
void print_message(const char *str)
{
    printf("[enclave] %s\n", str);
}

static struct enclave_state *state_of(sgx_enclave_id_t eid)
{
    for (int i = 0; i < MAX_ENCLAVES; i++)
        if (__prism_enclaves[i].active && __prism_enclaves[i].otype == eid)
            return &__prism_enclaves[i];
    return NULL;
}

/* Request a report; returns 0 on success and prints it when `dump` is set. */
static int get_report(struct enclave_state *es, const uint8_t chal[TEE_MEASUREMENT_SZ],
                      struct tee_att_report *rep, int dump)
{
    memset(rep, 0, sizeof(*rep));
    rep->tar_otype = es->otype;
    memcpy(rep->tar_attest_chal, chal, TEE_MEASUREMENT_SZ);
    if (ioctl(es->fd, TEE_IOCTL_GEN_ATT, rep) < 0) {
        if (dump)
            printf("    GEN_ATT failed: %s\n", strerror(errno));
        return -1;
    }
    if (dump) {
        printf("ATTEST otype=0x%lx\n", (unsigned long)rep->tar_otype);
        hex_line("chal", rep->tar_attest_chal, TEE_MEASUREMENT_SZ);
        hex_line("measurement", rep->tar_measurement, TEE_MEASUREMENT_SZ);
        hex_line("hmm_measurement", rep->tar_bbl_measurement, TEE_MEASUREMENT_SZ);
        hex_line("sig", rep->tar_attest_sig, TEE_ATTEST_SIG_SZ);
        hex_line("pubkey", es->attest_pubkey, TEE_ATTEST_KEY_SZ);
    }
    return 0;
}

/* Signal handler for stale capability tests */
static sigjmp_buf jb;
static volatile int last_sig;
static void on_fault(int sig) { last_sig = sig; siglongjmp(jb, 1); }

/* Try to invoke a stale enclave. Two outcomes are acceptable and both prove
 * the stale pair is dead: (a) the cinvoke itself raises a CHERI/CAM signal
 * in the host, or (b) the entry reaches enclave mode, faults there (the
 * colour has no live enclave), and the HMM's terminal-fault path returns to
 * the host with a0 = TEE_FAULT_MAGIC (tee_enclave_fault). Returns 1 if either
 * happened, 0 if the call returned anything else. */
#define TEE_FAULT_MAGIC 0x544C4146UL
static volatile unsigned long stale_ret;
static int stale_cinvoke_caught(void *code_cap, void *data_cap)
{
    last_sig = 0;
    stale_ret = 0;
    if (sigsetjmp(jb, 1) == 0) {
        stale_ret = tee_cinvoke_ecall(code_cap, data_cap, NULL);
        return stale_ret == TEE_FAULT_MAGIC;
    }
    return 1;  /* caught signal */
}

/* ========================================================================== */
/* Phase 1: Lifecycle churn (6 colours)                                      */
/* ========================================================================== */
static int phase1_lifecycle_churn(const char *enclave_path)
{
    printf("\n=== Phase 1: Lifecycle churn ===\n");
    sgx_launch_token_t token = {0};
    int updated = 0;
    sgx_enclave_id_t eids[6];
    uint64_t prev_otype = 0;
    uint8_t test_data[] = {1, 2, 3, 4};
    uint32_t expected_checksum = 0;
    for (int i = 0; i < sizeof(test_data); i++)
        expected_checksum = (expected_checksum * 31) + test_data[i];

    /* Create 3 enclaves */
    printf("\nCreating 3 enclaves...\n");
    for (int i = 0; i < 3; i++) {
        if (sgx_create_enclave(enclave_path, 0, &token, &updated, &eids[i], NULL) != SGX_SUCCESS) {
            fprintf(stderr, "Phase 1: failed to create enclave %d\n", i);
            return 0;
        }
        printf("  Created enclave %d (eid=0x%lx)\n", i, (unsigned long)eids[i]);
        
        /* Check otype strictly increasing */
        if (prev_otype != 0 && eids[i] <= prev_otype) {
            fprintf(stderr, "Phase 1: otype not strictly increasing: 0x%lx <= 0x%lx\n",
                    (unsigned long)eids[i], (unsigned long)prev_otype);
            return 0;
        }
        prev_otype = eids[i];
        
        /* ECALL each enclave to verify it works */
        uint32_t result = 0;
        sgx_status_t ret = checksum_ecall(eids[i], &result, test_data, sizeof(test_data));
        if (ret != SGX_SUCCESS || result != expected_checksum) {
            fprintf(stderr, "Phase 1: enclave %d ECALL failed or wrong checksum\n", i);
            return 0;
        }
    }
    check("[1.1] created 3 enclaves, otypes strictly increasing, all callable", 1);

    /* Destroy in LIFO order (2, 1, 0) */
    printf("\nDestroying in LIFO order (2, 1, 0)...\n");
    for (int i = 2; i >= 0; i--) {
        sgx_destroy_enclave(eids[i]);
        printf("  Destroyed enclave %d\n", i);
        
        /* Check remaining enclaves still work */
        for (int j = 0; j < i; j++) {
            uint32_t result = 0;
            sgx_status_t ret = checksum_ecall(eids[j], &result, test_data, sizeof(test_data));
            if (ret != SGX_SUCCESS || result != expected_checksum) {
                fprintf(stderr, "Phase 1: enclave %d failed after destroying %d\n", j, i);
                return 0;
            }
        }
    }
    check("[1.2] LIFO destroy: remaining enclaves work after each destroy", 1);

    /* Create 3 more enclaves */
    printf("\nCreating 3 more enclaves...\n");
    for (int i = 3; i < 6; i++) {
        if (sgx_create_enclave(enclave_path, 0, &token, &updated, &eids[i], NULL) != SGX_SUCCESS) {
            fprintf(stderr, "Phase 1: failed to create enclave %d\n", i);
            return 0;
        }
        printf("  Created enclave %d (eid=0x%lx)\n", i, (unsigned long)eids[i]);
        
        /* Check otype strictly increasing */
        if (eids[i] <= prev_otype) {
            fprintf(stderr, "Phase 1: otype not strictly increasing: 0x%lx <= 0x%lx\n",
                    (unsigned long)eids[i], (unsigned long)prev_otype);
            return 0;
        }
        prev_otype = eids[i];
        
        /* ECALL each enclave */
        uint32_t result = 0;
        sgx_status_t ret = checksum_ecall(eids[i], &result, test_data, sizeof(test_data));
        if (ret != SGX_SUCCESS || result != expected_checksum) {
            fprintf(stderr, "Phase 1: enclave %d ECALL failed\n", i);
            return 0;
        }
    }
    check("[1.3] created 3 more enclaves, otypes still strictly increasing", 1);

    /* Destroy in FIFO order (3, 4, 5) */
    printf("\nDestroying in FIFO order (3, 4, 5)...\n");
    for (int i = 3; i < 6; i++) {
        sgx_destroy_enclave(eids[i]);
        printf("  Destroyed enclave %d\n", i);
        
        /* Check remaining enclaves still work */
        for (int j = i + 1; j < 6; j++) {
            uint32_t result = 0;
            sgx_status_t ret = checksum_ecall(eids[j], &result, test_data, sizeof(test_data));
            if (ret != SGX_SUCCESS || result != expected_checksum) {
                fprintf(stderr, "Phase 1: enclave %d failed after destroying %d\n", j, i);
                return 0;
            }
        }
    }
    check("[1.4] FIFO destroy: remaining enclaves work after each destroy", 1);

    printf("Phase 1 complete (used 6 colours)\n");
    return 1;
}

/* ========================================================================== */
/* Phase 2: Attestation under load (1 colour)                                */
/* ========================================================================== */
static int phase2_attestation_load(const char *enclave_path)
{
    printf("\n=== Phase 2: Attestation under load ===\n");
    sgx_launch_token_t token = {0};
    int updated = 0;
    sgx_enclave_id_t eid;
    
    if (sgx_create_enclave(enclave_path, 0, &token, &updated, &eid, NULL) != SGX_SUCCESS) {
        fprintf(stderr, "Phase 2: failed to create enclave\n");
        return 0;
    }
    struct enclave_state *es = state_of(eid);
    printf("Created enclave (eid=0x%lx)\n", (unsigned long)eid);
    hex_line("create_measurement", es->measurement, TEE_MEASUREMENT_SZ);

    const int N_REPORTS = n_reports;
    uint64_t *sig_hashes = malloc(N_REPORTS * sizeof(uint64_t));
    if (!sig_hashes) {
        fprintf(stderr, "Phase 2: malloc failed\n");
        return 0;
    }

    uint8_t first_measurement[TEE_MEASUREMENT_SZ];
    uint8_t first_hmm_measurement[TEE_MEASUREMENT_SZ];
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);

    printf("\nGenerating %d attestation reports...\n", N_REPORTS);
    for (int i = 0; i < N_REPORTS; i++) {
        uint8_t chal[TEE_MEASUREMENT_SZ];
        arc4random_buf(chal, sizeof(chal));
        
        struct tee_att_report rep;
        int dump = (i < 3);  /* Print first 3 reports in full */
        if (get_report(es, chal, &rep, dump) != 0) {
            fprintf(stderr, "Phase 2: report %d failed\n", i);
            free(sig_hashes);
            return 0;
        }
        
        if (i == 0) {
            memcpy(first_measurement, rep.tar_measurement, TEE_MEASUREMENT_SZ);
            memcpy(first_hmm_measurement, rep.tar_bbl_measurement, TEE_MEASUREMENT_SZ);
        } else {
            /* Check measurement and hmm_measurement identical across all reports */
            if (memcmp(rep.tar_measurement, first_measurement, TEE_MEASUREMENT_SZ) != 0) {
                fprintf(stderr, "Phase 2: report %d measurement differs from report 0\n", i);
                free(sig_hashes);
                return 0;
            }
            if (memcmp(rep.tar_bbl_measurement, first_hmm_measurement, TEE_MEASUREMENT_SZ) != 0) {
                fprintf(stderr, "Phase 2: report %d hmm_measurement differs from report 0\n", i);
                free(sig_hashes);
                return 0;
            }
        }
        
        sig_hashes[i] = hash_sig(rep.tar_attest_sig);
    }

    clock_gettime(CLOCK_MONOTONIC, &t1);
    double elapsed = (t1.tv_sec - t0.tv_sec) + (t1.tv_nsec - t0.tv_nsec) / 1e9;
    printf("Generated %d reports in %.3f seconds (%.1f reports/s)\n",
           N_REPORTS, elapsed, N_REPORTS / elapsed);

    /* Check no two signatures are equal */
    int all_unique = 1;
    for (int i = 0; i < N_REPORTS && all_unique; i++) {
        for (int j = i + 1; j < N_REPORTS; j++) {
            if (sig_hashes[i] == sig_hashes[j]) {
                fprintf(stderr, "Phase 2: signature hash collision at reports %d and %d\n", i, j);
                all_unique = 0;
                break;
            }
        }
    }
    free(sig_hashes);

    char l21[64]; snprintf(l21, sizeof l21, "[2.1] all %d reports succeeded", N_REPORTS);
    check(l21, 1);
    check("[2.2] measurement and hmm_measurement identical across all reports", 1);
    check("[2.3] all signatures unique (no two equal)", all_unique);

    sgx_destroy_enclave(eid);
    printf("Phase 2 complete (used 1 colour)\n");
    return 1;
}

/* ========================================================================== */
/* Phase 3: Stale state (1 colour)                                          */
/* ========================================================================== */
static int phase3_stale_state(const char *enclave_path)
{
    printf("\n=== Phase 3: Stale state ===\n");
    
    /* Install signal handler for stale cap tests */
    struct sigaction sa = {0};
    sa.sa_handler = on_fault;
    sigaction(SIGBUS, &sa, NULL);
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGPROT, &sa, NULL);

    sgx_launch_token_t token = {0};
    int updated = 0;
    sgx_enclave_id_t eid1, eid2;
    
    /* Create first enclave */
    if (sgx_create_enclave(enclave_path, 0, &token, &updated, &eid1, NULL) != SGX_SUCCESS) {
        fprintf(stderr, "Phase 3: failed to create enclave 1\n");
        return 0;
    }
    struct enclave_state *es1 = state_of(eid1);
    printf("Created enclave 1 (eid=0x%lx)\n", (unsigned long)eid1);
    
    /* Save its caps and otype before destroy */
    void *old_code_cap = es1->code_cap;
    void *old_data_cap = es1->data_cap;
    uint64_t old_otype = es1->otype;
    int old_fd_saved = es1->fd;  /* Will be closed by destroy */
    
    /* Destroy the enclave */
    sgx_destroy_enclave(eid1);
    printf("Destroyed enclave 1\n");
    
    /* Create a new enclave */
    if (sgx_create_enclave(enclave_path, 0, &token, &updated, &eid2, NULL) != SGX_SUCCESS) {
        fprintf(stderr, "Phase 3: failed to create enclave 2\n");
        return 0;
    }
    struct enclave_state *es2 = state_of(eid2);
    printf("Created enclave 2 (eid=0x%lx)\n", (unsigned long)eid2);
    
    /* Test 1: GEN_ATT with the old otype on the new fd → must fail with EINVAL */
    struct tee_att_report rep;
    memset(&rep, 0, sizeof(rep));
    rep.tar_otype = old_otype;  /* Old, destroyed enclave's otype */
    uint8_t chal[TEE_MEASUREMENT_SZ];
    arc4random_buf(chal, sizeof(chal));
    memcpy(rep.tar_attest_chal, chal, TEE_MEASUREMENT_SZ);
    
    int gen_att_failed = (ioctl(es2->fd, TEE_IOCTL_GEN_ATT, &rep) < 0 && errno == EINVAL);
    check("[3.1] GEN_ATT with old otype on new fd -> EINVAL", gen_att_failed);
    
    /* Test 2: cinvoke with the stale caps → must catch a signal */
    int caught = stale_cinvoke_caught(old_code_cap, old_data_cap);
    check("[3.2] cinvoke with stale caps -> denied (signal or TEE_FAULT_MAGIC)", caught);
    if (last_sig) {
        const char *signame = last_sig == SIGPROT ? "SIGPROT" :
                              last_sig == SIGBUS ? "SIGBUS" :
                              last_sig == SIGSEGV ? "SIGSEGV" : "unknown";
        printf("    (caught %s)\n", signame);
    } else {
        printf("    (cinvoke returned 0x%lx%s, a1=0x%lx)\n", (unsigned long)stale_ret,
               stale_ret == TEE_FAULT_MAGIC ? " = TEE_FAULT_MAGIC" : "",
               (unsigned long)__prism_last_a1);
    }
    
    /* Test 3: the new enclave still works */
    uint8_t test_data[] = {5, 6, 7, 8};
    uint32_t expected_checksum = 0;
    for (unsigned i = 0; i < sizeof(test_data); i++)
        expected_checksum = (expected_checksum * 31) + test_data[i];
    uint32_t result = 0;
    sgx_status_t ret = checksum_ecall(eid2, &result, test_data, sizeof(test_data));
    check("[3.3] new enclave still works after stale tests", ret == SGX_SUCCESS && result == expected_checksum);
    
    sgx_destroy_enclave(eid2);
    printf("Phase 3 complete (used 1 colour)\n");
    return 1;
}

/* ========================================================================== */
/* Optional mode: exhaust colours (DO NOT USE in default test run)           */
/* ========================================================================== */
static int exhaust_mode(const char *enclave_path)
{
    printf("\n=== Exhaust mode (WARNING: ends boot colour budget) ===\n");
    sgx_launch_token_t token = {0};
    int updated = 0;
    sgx_enclave_id_t eids[64];  /* Max possible in the system */
    int count = 0;
    
    printf("Creating enclaves until exhaustion...\n");
    while (count < 64) {
        sgx_status_t ret = sgx_create_enclave(enclave_path, 0, &token, &updated, &eids[count], NULL);
        if (ret != SGX_SUCCESS) {
            printf("Creation failed after %d enclaves (errno=%d: %s)\n", count, errno, strerror(errno));
            break;
        }
        printf("  Created enclave %d (eid=0x%lx)\n", count, (unsigned long)eids[count]);
        count++;
    }
    
    check("[exhaust] created enclaves until failure, clean error (not crash)", count > 0);
    
    /* Destroy all */
    printf("Destroying all %d enclaves...\n", count);
    for (int i = 0; i < count; i++) {
        sgx_destroy_enclave(eids[i]);
    }
    
    /* Try to create one more → should still fail (colours never return) */
    sgx_enclave_id_t eid_post;
    sgx_status_t ret = sgx_create_enclave(enclave_path, 0, &token, &updated, &eid_post, NULL);
    check("[exhaust] after destroy all, create still fails (colours never return)", ret != SGX_SUCCESS);
    
    printf("Exhaust mode complete (colours exhausted after %d creates)\n", count);
    return 1;
}

/* ========================================================================== */
/* Main                                                                       */
/* ========================================================================== */
int main(int argc, char *argv[])
{
    const char *enclave_path = "./churn_enclave.so";
    int exhaust = 0;
    
    /* Parse arguments */
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--reports") == 0 && i + 1 < argc) {
            n_reports = atoi(argv[++i]);
            if (n_reports < 3) n_reports = 3;
        } else if (strcmp(argv[i], "--exhaust") == 0) {
            exhaust = 1;
        } else {
            enclave_path = argv[i];
        }
    }
    
    printf("=== PRISM churn test ===\n");
    
    if (exhaust) {
        if (!exhaust_mode(enclave_path)) {
            printf("=== FAIL ===\n");
            return 1;
        }
    } else {
        /* Default mode: 3 phases, uses 6+1+1=8 colours total */
        if (!phase1_lifecycle_churn(enclave_path)) {
            printf("=== FAIL ===\n");
            return 1;
        }
        if (!phase2_attestation_load(enclave_path)) {
            printf("=== FAIL ===\n");
            return 1;
        }
        if (!phase3_stale_state(enclave_path)) {
            printf("=== FAIL ===\n");
            return 1;
        }
    }
    
    printf("\nSummary: %d passed, %d failed\n", n_pass, n_fail);
    if (n_fail == 0) {
        printf("=== ALL PASS ===\n");
        return 0;
    }
    printf("=== FAIL ===\n");
    return 1;
}
