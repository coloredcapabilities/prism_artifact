/*
 * App.c — isolation negative tests (host side).
 *
 * Each case is an access that the paper's security properties say must be
 * denied by the Hue-Addressed Memory (HAM); a denial surfaces either as a
 * signal in the host (SIGBUS/SIGSEGV/SIGPROT, caught here) or as
 * SGX_ERROR_ENCLAVE_LOST for an access made inside an enclave.
 *
 *   [1] host reads enclave A's memory through its own (hue-less) capability,
 *       while A is idle (region valid, inactive)             -> denied
 *   [2] host uses a hue capability leaked by A, A idle         -> denied
 *   [3] enclave A reads enclave B's memory via a host pointer   -> ENCLAVE_LOST
 *   [4] A's secret is intact afterwards                         -> SGX_SUCCESS, 1
 *   [5] after destroying A, host uses the leaked hue capability -> denied
 *       (the HMM scrubbed and retired the region; the kernel unmapped it, so
 *        this surfaces as SIGSEGV rather than a HAM denial)
 *   [6] enclave B still works after A's destruction             -> SGX_SUCCESS
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <setjmp.h>
#include "sgx_urts.h"
#include "sgx_error.h"
#include "Enclave_u.h"
#include "ecall_table.h"   /* __prism_enclaves: enclave mapping base */

#ifndef SIGPROT
#define SIGPROT 34
#endif

void print_message(const char *str) { printf("[enclave] %s\n", str); }

static sigjmp_buf jb;
static volatile int last_sig;
static void on_fault(int sig) { last_sig = sig; siglongjmp(jb, 1); }
static const char *signame(int s) { return s == SIGBUS ? "SIGBUS (HAM denial)" : s == SIGSEGV ? "SIGSEGV (no mapping)" : s == SIGPROT ? "SIGPROT (CHERI)" : "signal"; }

/* Try to read one byte through cap; returns 1 if the read was denied (fault). */
static int denied_read(volatile const uint8_t *cap, uint8_t *val)
{
    last_sig = 0;
    if (sigsetjmp(jb, 1) == 0) {
        *val = *cap;
        return 0;
    }
    return 1;
}

static struct enclave_state *state_of(sgx_enclave_id_t eid)
{
    for (int i = 0; i < MAX_ENCLAVES; i++)
        if (__prism_enclaves[i].active && __prism_enclaves[i].otype == eid)
            return &__prism_enclaves[i];
    return NULL;
}

static int pass = 1;
static void verdict(int ok, const char *msg)
{
    printf("    %s %s\n", ok ? "PASS" : "FAIL", msg);
    if (!ok) pass = 0;
}

int main(int argc, char *argv[])
{
    const char *path = (argc > 1) ? argv[1] : "./isolation_enclave.so";
    sgx_enclave_id_t a, b;
    sgx_launch_token_t tok = {0};
    int upd = 0;
    sgx_status_t ret;
    uint8_t v = 0;

    struct sigaction sa = {0};
    sa.sa_handler = on_fault;
    sigaction(SIGBUS, &sa, NULL); sigaction(SIGSEGV, &sa, NULL); sigaction(SIGPROT, &sa, NULL);

    if (sgx_create_enclave(path, 0, &tok, &upd, &a, NULL) != SGX_SUCCESS) { fprintf(stderr, "create A failed\n"); return 1; }
    if (sgx_create_enclave(path, 0, &tok, &upd, &b, NULL) != SGX_SUCCESS) { fprintf(stderr, "create B failed\n"); return 1; }
    struct enclave_state *sa_ = state_of(a), *sb_ = state_of(b);
    if (!sa_ || !sb_) { fprintf(stderr, "no enclave state\n"); return 1; }
    printf("A: eid=%lu region %p (+0x%zx)   B: eid=%lu region %p\n",
           (unsigned long)a, sa_->mmap_base, sa_->mmap_size, (unsigned long)b, sb_->mmap_base);

    void *leaked = NULL;
    ret = ecall_set_secret(a, (void *)&leaked);
    printf("\n[0] ecall_set_secret(A) -> 0x%x, leaked cap %p\n", ret, leaked);
    verdict(ret == SGX_SUCCESS && leaked != NULL, "A wrote its secret and leaked a hue capability");

    printf("\n[1] host reads A's memory through its own mapping (hue-less capability)\n");
    volatile const uint8_t *host_view = (volatile const uint8_t *)((char *)sa_->mmap_base + sa_->mmap_size / 2);
    verdict(denied_read(host_view, &v) && last_sig == SIGBUS, last_sig ? signame(last_sig) : "NOT denied: host read enclave memory");

    printf("\n[2] host uses the leaked hue capability while A is idle\n");
    verdict(denied_read((volatile const uint8_t *)leaked, &v) && last_sig == SIGBUS, last_sig ? signame(last_sig) : "NOT denied: leaked hue capability readable by host");

    printf("\n[3] enclave A reads enclave B's memory through a host pointer\n");
    uint8_t out = 0;
    ret = ecall_read_host(a, &out, (const uint8_t *)((char *)sb_->mmap_base + sb_->mmap_size / 2));
    printf("    -> 0x%x\n", ret);
    verdict(ret == SGX_ERROR_ENCLAVE_LOST, "denied (HMM caught the cross-enclave access)");

    printf("\n[4] A's secret intact after the attempts\n");
    int intact = 0; ret = ecall_check_secret(a, &intact);
    verdict(ret == SGX_SUCCESS && intact == 1, "secret intact, A still usable after the caught fault");

    printf("\n[5] destroy A (HMM scrubs the region and retires hue A; kernel unmaps it), then host uses the leaked capability\n");
    sgx_destroy_enclave(a);
    verdict(denied_read((volatile const uint8_t *)leaked, &v), last_sig ? signame(last_sig) : "NOT denied: capability into a destroyed enclave readable");

    printf("\n[6] enclave B still works\n");
    ret = ecall_set_secret(b, (void *)&leaked);
    verdict(ret == SGX_SUCCESS, "B runs normally after A's destruction");
    sgx_destroy_enclave(b);

    printf("\n=== %s ===\n", pass ? "ALL PASS" : "FAILURE");
    return pass ? 0 : 1;
}
