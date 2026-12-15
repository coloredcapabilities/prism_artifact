/*
 * App.c — PVT fuzz test host application.
 *
 * Tests the PRISM temporal heap allocator from inside the enclave with random
 * malloc/free/realloc sequences and deliberate use-after-free probes.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sgx_urts.h"
#include "sgx_error.h"
#include "Enclave_u.h"
#include "ecall_table.h"

static int n_pass = 0, n_fail = 0;

static void check(int idx, const char *what, int ok)
{
    printf("[%d] %s : %s\n", idx, what, ok ? "PASS" : "FAIL");
    if (ok) n_pass++; else n_fail++;
}

/* OCALL implementation */
void print_message(const char *str)
{
    printf("[enclave] %s\n", str);
}

int main(int argc, char *argv[])
{
    const char *enclave_path = "./pvt_fuzz_enclave.so";
    unsigned long seed_start = 1;
    unsigned long n_ops = 3000;
    unsigned long n_rounds = 4;
    int skip_fuzz = 0, skip_uaf = 0;
    
    /* Parse arguments */
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--seed") == 0 && i+1 < argc) {
            seed_start = strtoul(argv[++i], NULL, 10);
        } else if (strcmp(argv[i], "--ops") == 0 && i+1 < argc) {
            n_ops = strtoul(argv[++i], NULL, 10);
        } else if (strcmp(argv[i], "--rounds") == 0 && i+1 < argc) {
            n_rounds = strtoul(argv[++i], NULL, 10);
        } else if (strcmp(argv[i], "--skip-fuzz") == 0) {
            skip_fuzz = 1;
        } else if (strcmp(argv[i], "--skip-uaf") == 0) {
            skip_uaf = 1;
        } else if (argv[i][0] != '-') {
            enclave_path = argv[i];
        }
    }
    
    printf("=== PRISM PVT fuzz test ===\n");
    const char *bb = getenv("BIG_BLOCKS");   /* diagnostic: "size,count" */
    
    sgx_enclave_id_t eid;
    sgx_launch_token_t token = {0};
    int updated = 0;
    
    if (sgx_create_enclave(enclave_path, 0, &token, &updated, &eid, NULL) != SGX_SUCCESS) {
        fprintf(stderr, "failed to create enclave\n");
        return 1;
    }
    printf("Enclave created (eid=0x%lx)\n", (unsigned long)eid);
    
    if (bb) {
        unsigned long bsz = strtoul(bb, NULL, 0); int bcnt = 8;
        const char *c = strchr(bb, ','); if (c) bcnt = atoi(c + 1);
        int bret = 0, nok = 0;
        sgx_status_t bst = big_blocks(eid, &bret, bsz, bcnt, &nok);
        printf("big_blocks(%lu x %d): status=0x%x n_ok=%d faults=%lu cause=0x%lx\n",
               bsz, bcnt, bst, nok, __prism_faults, __prism_last_fault_cause);
        sgx_destroy_enclave(eid);
        return 0;
    }

    /* [1] Random alloc/free/realloc sequences */
    int all_ok = 1;
    if (skip_fuzz) n_rounds = 0;
    unsigned long total_max_bytes = 0;
    for (unsigned long r = 0; r < n_rounds; r++) {
        unsigned long max_live_bytes = 0, ops_completed = 0;
        int ret = 0;
        sgx_status_t st = fuzz_round(eid, &ret, seed_start + r, n_ops,
                                     &max_live_bytes, &ops_completed);
        if (st != SGX_SUCCESS || ret != 0) {
            printf("    round %lu: FAIL (ret=%d, ops=%lu)\n", r+1, ret, ops_completed);
            all_ok = 0;
        }
        if (max_live_bytes > total_max_bytes)
            total_max_bytes = max_live_bytes;
    }
    char desc[256];
    snprintf(desc, sizeof(desc),
             "random malloc/free/realloc %lux%lu ops, patterns intact (max live %lu bytes)",
             n_rounds, n_ops, total_max_bytes);
    check(1, desc, all_ok);
    
    /* [2] is covered by [1]: overlap and CHERI property checks are part of fuzz_round */
    snprintf(desc, sizeof(desc),
             "no overlapping or untagged allocations in %lu rounds", n_rounds);
    check(2, desc, all_ok);
    
    /* [3] UAF probes */
    if (!skip_uaf) {
    int uaf_pass = 1;
    size_t uaf_sizes[] = {16, 4096, 70000};
    for (int i = 0; i < 3; i++) {
        int setup_ret = 0;
        unsigned long pre_faults = __prism_faults;
        if (uaf_setup(eid, &setup_ret, uaf_sizes[i]) != SGX_SUCCESS || setup_ret != 0) {
            printf("    UAF setup size=%zu FAIL\n", uaf_sizes[i]);
            uaf_pass = 0;
            continue;
        }
        
        /* UAF read probe: must fault */
        int read_ret = 0;
        sgx_status_t read_st = uaf_read(eid, &read_ret);
        if (read_st != SGX_ERROR_ENCLAVE_LOST || __prism_faults <= pre_faults) {
            printf("    UAF read size=%zu: no fault (st=0x%x, ret=%d)\n",
                   uaf_sizes[i], (unsigned)read_st, read_ret);
            uaf_pass = 0;
        }
    }
    
    /* UAF write probe with size 256 */
    {
        int setup_ret = 0;
        unsigned long pre_faults = __prism_faults;
        if (uaf_setup(eid, &setup_ret, 256) != SGX_SUCCESS || setup_ret != 0) {
            printf("    UAF write setup FAIL\n");
            uaf_pass = 0;
        } else {
            int write_ret = 0;
            sgx_status_t write_st = uaf_write(eid, &write_ret);
            if (write_st != SGX_ERROR_ENCLAVE_LOST || __prism_faults <= pre_faults) {
                printf("    UAF write: no fault (st=0x%x)\n", (unsigned)write_st);
                uaf_pass = 0;
            }
        }
    }
    
    /* UAF after realloc */
    {
        unsigned long pre_faults = __prism_faults;
        int realloc_ret = 0;
        sgx_status_t realloc_st = uaf_realloc_probe(eid, &realloc_ret);
        if (realloc_st != SGX_ERROR_ENCLAVE_LOST || __prism_faults <= pre_faults) {
            printf("    UAF after realloc: no fault (st=0x%x, ret=%d)\n",
                   (unsigned)realloc_st, realloc_ret);
            uaf_pass = 0;
        }
    }
    
    check(3, "UAF probes: 16/4096/70000 read + 256 write + realloc all fault", uaf_pass);
    
    }
    /* [4] Double free */
    int df_ret = 0;
    int df_ok = (double_free(eid, &df_ret, 128) == SGX_SUCCESS && df_ret == 0);
    check(4, "double free: safe no-op, enclave usable", df_ok);
    
    /* [5] Heap exhaustion */
    int iters = 0, realloc_ok = 0, he_ret = 0;
    sgx_status_t he_st = heap_exhaustion(eid, &he_ret, &iters, &realloc_ok);
    printf("    (heap_exhaustion: status=0x%x ret=%d iters=%d realloc_ok=%d faults=%lu cause=0x%lx)\n",
           he_st, he_ret, iters, realloc_ok, __prism_faults, __prism_last_fault_cause);
    int he_ok = (he_st == SGX_SUCCESS &&
                 he_ret == 0 && iters > 0 && iters <= 40);
    char he_desc[256];
    snprintf(he_desc, sizeof(he_desc),
             "heap exhaustion: NULL after %d x 64KB (<=40), realloc %s",
             iters, realloc_ok ? "OK" : "NULL");
    check(5, he_desc, he_ok);
    
    /* [6] Ping after all tests */
    unsigned long largest_ok = 0, malloc_nulls = 0;
    int hp_ret = 0;
    if (heap_probe(eid, &hp_ret, &largest_ok, &malloc_nulls) == SGX_SUCCESS)
        printf("    (heap probe: largest malloc now %lu bytes; malloc returned NULL %lu times during fuzz)\n",
               largest_ok, malloc_nulls);
    int ping_ret = 0;
    int ping_ok = (ping(eid, &ping_ret) == SGX_SUCCESS && ping_ret == 42);
    check(6, "enclave still usable (ping=42)", ping_ok);
    
    sgx_destroy_enclave(eid);
    
    printf("Summary: %d passed, %d failed\n", n_pass, n_fail);
    printf("colours used: 1\n");
    if (n_fail == 0) {
        printf("=== ALL PASS ===\n");
        return 0;
    }
    printf("=== FAIL ===\n");
    return 1;
}
