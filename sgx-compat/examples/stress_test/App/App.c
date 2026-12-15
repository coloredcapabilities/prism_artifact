/*
 * App.c — Stress test host application.
 *
 * Validates:
 *   - Asynchronous interrupt exits/resumes (reported via __prism_intr_resumes)
 *   - OCALL dispatch correctness under load
 *   - Enclave heap stability
 *   - Multi-enclave operation and colour retirement
 *
 * Usage: stress_app <enclave.so> [--seconds N] [--iters N]
 *   --seconds N : run for N seconds (default 20)
 *   --iters N   : run N rounds and ignore time
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "sgx_urts.h"
#include "sgx_error.h"
#include "Enclave_u.h"
#include "ecall_table.h"
#include "stress_fn.h"

/* OCALL implementations */
void ocall_ping(uint64_t v, uint64_t *r)
{
    *r = v ^ 0x5a5a5a5a5a5a5a5aULL;
}

void ocall_print(const char *s)
{
    printf("[enclave] %s\n", s);
}

static uint64_t g_fail_reports = 0;
static void report_fail(const char *what, uint64_t round, sgx_status_t st)
{
    if (g_fail_reports++ < 8)
        printf("FAIL round %llu: %s -> status 0x%x (last fault cause 0x%lx)\n",
               (unsigned long long)round, what, st, __prism_last_fault_cause);
}

/* Command-line parsing */
static void usage(const char *prog)
{
    fprintf(stderr, "Usage: %s <enclave.so> [--seconds N] [--iters N]\n", prog);
    exit(1);
}

int main(int argc, char *argv[])
{
    setvbuf(stdout, NULL, _IOLBF, 0);   /* keep stdout ordered with stderr in logs */
    const char *enclave_path = NULL;
    int mode_seconds = 1;  /* 1 = time-based, 0 = iteration-based */
    int duration = 20;
    uint64_t max_iters = 0;

    /* Parse args */
    if (argc < 2) usage(argv[0]);
    enclave_path = argv[1];
    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--seconds") == 0 && i+1 < argc) {
            duration = atoi(argv[++i]);
            mode_seconds = 1;
        } else if (strcmp(argv[i], "--iters") == 0 && i+1 < argc) {
            max_iters = strtoull(argv[++i], NULL, 10);
            mode_seconds = 0;
        } else {
            usage(argv[0]);
        }
    }

    printf("=== PRISM stress test ===\n");
    printf("Enclave: %s\n", enclave_path);
    if (mode_seconds)
        printf("Duration: %d seconds\n", duration);
    else
        printf("Iterations: %llu\n", (unsigned long long)max_iters);

    /* Create two enclaves A and B */
    sgx_enclave_id_t eid_a, eid_b;
    sgx_launch_token_t token = {0};
    int updated = 0;
    sgx_status_t ret;

    ret = sgx_create_enclave(enclave_path, 0, &token, &updated, &eid_a, NULL);
    if (ret != SGX_SUCCESS) {
        fprintf(stderr, "Failed to create enclave A: %d\n", ret);
        return 1;
    }

    ret = sgx_create_enclave(enclave_path, 0, &token, &updated, &eid_b, NULL);
    if (ret != SGX_SUCCESS) {
        fprintf(stderr, "Failed to create enclave B: %d\n", ret);
        sgx_destroy_enclave(eid_a);
        return 1;
    }

    printf("created A (eid=%lu) B (eid=%lu)\n",
           (unsigned long)eid_a, (unsigned long)eid_b);

    /* Phase 1: stress loop with A and B */
    uint64_t rounds = 0, ecalls = 0, failures = 0;
    time_t start = time(NULL);
    time_t last_progress = start;

    printf("Phase 1: stress loop (A and B)...\n");

    while (1) {
        /* Check termination */
        if (mode_seconds) {
            if ((time(NULL) - start) >= duration) break;
        } else {
            if (rounds >= max_iters) break;
        }

        /* Alternate between A and B */
        sgx_enclave_id_t eid = (rounds % 2 == 0) ? eid_a : eid_b;

        /* ecall_noop */
        ret = ecall_noop(eid);
        ecalls++;
        if (ret != SGX_SUCCESS) { failures++; report_fail("ecall_noop", rounds, ret); }

        /* ecall_compute with deterministic seed */
        uint64_t seed = 0x123456789abcdefULL ^ (rounds * 0x9e3779b97f4a7c15ULL);
        uint64_t result = 0;
        ret = ecall_compute(eid, 200000, seed, &result);
        ecalls++;
        if (ret != SGX_SUCCESS) {
            failures++; report_fail("ecall_compute", rounds, ret);
        } else {
            /* Verify against host-side computation */
            uint64_t expected = stress_compute(seed, 200000);
            if (result != expected) {
                printf("MISMATCH: round %llu expected %llx got %llx\n",
                       (unsigned long long)rounds,
                       (unsigned long long)expected,
                       (unsigned long long)result);
                failures++;
            }
        }

        /* ecall_ocall_storm(16) */
        uint64_t mismatches = 0;
        ret = ecall_ocall_storm(eid, 16, &mismatches);
        ecalls++;
        if (ret != SGX_SUCCESS) { failures++; report_fail("ecall_ocall_storm", rounds, ret); }
        if (mismatches > 0) {
            printf("OCALL mismatches: %llu\n", (unsigned long long)mismatches);
            failures++;
        }

        /* ecall_malloc_churn(64) */
        uint64_t bad = 0;
        ret = ecall_malloc_churn(eid, 64, &bad);
        ecalls++;
        if (ret != SGX_SUCCESS) { failures++; report_fail("ecall_malloc_churn", rounds, ret); }
        if (bad > 0) {
            printf("Heap corruptions: %llu\n", (unsigned long long)bad);
            failures++;
        }

        rounds++;

        /* Progress report every ~5 seconds */
        time_t now = time(NULL);
        if ((now - last_progress) >= 5) {
            unsigned long intr = __prism_intr_resumes;
            unsigned long oc = __prism_ocalls;
            printf("rounds=%llu ecalls=%llu ocalls=%lu intr_resumes=%lu\n",
                   (unsigned long long)rounds, (unsigned long long)ecalls,
                   oc, intr);
            last_progress = now;
        }
    }

    printf("Phase 1 complete: rounds=%llu\n", (unsigned long long)rounds);

    /* Phase 2: destroy A, create C, run ~1/4 more */
    printf("Phase 2: destroy A, create C, stress with B and C...\n");
    sgx_destroy_enclave(eid_a);

    sgx_enclave_id_t eid_c;
    ret = sgx_create_enclave(enclave_path, 0, &token, &updated, &eid_c, NULL);
    if (ret != SGX_SUCCESS) {
        fprintf(stderr, "Failed to create enclave C: %d\n", ret);
        sgx_destroy_enclave(eid_b);
        return 1;
    }
    printf("created C (eid=%llu)\n", (unsigned long long)eid_c);

    uint64_t phase2_budget = rounds / 4;
    if (phase2_budget < 10) phase2_budget = 10;
    uint64_t phase2_rounds = 0;

    while (phase2_rounds < phase2_budget) {
        /* Alternate between B and C */
        sgx_enclave_id_t eid = (phase2_rounds % 2 == 0) ? eid_b : eid_c;

        ret = ecall_noop(eid);
        ecalls++;
        if (ret != SGX_SUCCESS) failures++;

        uint64_t seed = 0xfedcba9876543210ULL ^ (phase2_rounds * 0x9e3779b97f4a7c15ULL);
        uint64_t result = 0;
        ret = ecall_compute(eid, 200000, seed, &result);
        ecalls++;
        if (ret != SGX_SUCCESS) {
            failures++;
        } else {
            uint64_t expected = stress_compute(seed, 200000);
            if (result != expected) failures++;
        }

        uint64_t mismatches = 0;
        ret = ecall_ocall_storm(eid, 16, &mismatches);
        ecalls++;
        if (ret != SGX_SUCCESS) failures++;
        if (mismatches > 0) failures++;

        uint64_t bad = 0;
        ret = ecall_malloc_churn(eid, 64, &bad);
        ecalls++;
        if (ret != SGX_SUCCESS) failures++;
        if (bad > 0) failures++;

        phase2_rounds++;
    }

    printf("Phase 2 complete: rounds=%llu\n", (unsigned long long)phase2_rounds);

    /* Cleanup */
    sgx_destroy_enclave(eid_b);
    sgx_destroy_enclave(eid_c);

    /* Final report */
    rounds += phase2_rounds;
    unsigned long intr = __prism_intr_resumes;
    unsigned long oc = __prism_ocalls;

    printf("rounds=%llu\n", (unsigned long long)rounds);
    printf("ecalls=%llu\n", (unsigned long long)ecalls);
    printf("ocalls=%lu\n", oc);
    printf("intr_resumes=%lu\n", intr);
    printf("failures=%llu\n", (unsigned long long)failures);

    int pass = (failures == 0 && intr > 0);
    if (pass) {
        printf("=== ALL PASS ===\n");
    } else if (intr == 0) {
        printf("=== FAILURE (no interrupt resumes observed) ===\n");
    } else {
        printf("=== FAILURE ===\n");
    }

    return pass ? 0 : 1;
}
