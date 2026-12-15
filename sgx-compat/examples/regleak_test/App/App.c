/*
 * regleak_test — does anything but a0/ca2 reach the host when an enclave
 * exits? (Register-file confidentiality on every exit path.)
 *
 * The enclave (Enclave/canary.S) loads a recognisable canary into every
 * integer register it may clobber, plus a tagged capability in cs1, and then
 * leaves through one of five paths:
 *   [1] normal ECALL return (trampoline .Lexit)
 *   [2] OCALL exit (__tee_ocall_exit) followed by a resume
 *   [3] abort() (__tee_abort_exit_with_caller)
 *   [4] timer interrupt while spinning (HMM tee_interrupt_save), then resume
 *   [5] CHERI fault (HMM tee_enclave_fault)
 * The host enters through App/regleak_cinvoke.S, which stores all 31
 * registers (with tags) at the return sentry before restoring anything.
 *
 * Pass criterion per exit: every register except a0 (exit status), a1
 * (0, or mcause on [5]) and ca2 (the sentry) is zero and untagged. [2] and
 * [4] additionally prove the resume path restores every register, tag
 * included (checksum / tag report from the enclave).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <cheriintrin.h>
#include <signal.h>
#include <ucontext.h>
#include <unistd.h>
#include "sgx_urts.h"
#include "sgx_ocall.h"
#include "Enclave_u.h"
#include "../../../urts/ecall_table.h"

#define OCALL_MAGIC     0x4C41434FUL
#define TEE_INTR_MAGIC  0x52544E49UL
#define TEE_FAULT_MAGIC 0x544C4146UL

extern uint64_t regleak_cinvoke(void *code_cap, void *data_cap, void *args, void *dump);
extern void __ocall_dispatch(ocall_buf_t *buf);   /* Generated/Enclave_u.c */

void ocall_ping(void) { }

static int passed, failed;

/* Diagnostic: a host-side CHERI fault would abort the run; report where. */
static void on_sigprot(int sig, siginfo_t *si, void *uc_)
{
    ucontext_t *uc = (ucontext_t *)uc_;
    fprintf(stderr, "HOST SIGNAL %d code=%d capreg=%d addr=%p sepcc=%#lp\n", sig, si->si_code,
            si->si_capreg, si->si_addr, (void *)uc->uc_mcontext.mc_capregs.cp_sepcc);
    fprintf(stderr, "  regleak_cinvoke=%#p\n", (void *)regleak_cinvoke);
    _exit(128 + sig);
}
static void *dump[32] __attribute__((aligned(16)));
static ocall_buf_t ocall_buf;

static const char *regname[32] = {
    "zero","ra","sp","gp","tp","t0","t1","t2","s0","s1","a0","a1","a2","a3","a4","a5",
    "a6","a7","s2","s3","s4","s5","s6","s7","s8","s9","s10","s11","t3","t4","t5","t6" };

static uint64_t canary_value(int n) { return (0x5CA7UL << 48) | ((uint64_t)n << 4) | 0x5; }

/* Check one dump. allow_a1: a1 may be non-zero (mcause). Returns leaks. */
static int check_dump(const char *what, int allow_a1)
{
    int leaks = 0;
    for (int i = 1; i < 32; i++) {
        if (i == 10 || i == 12) continue;          /* a0 = status, ca2 = sentry */
        uint64_t addr = cheri_address_get(dump[i]);
        int tag = cheri_tag_get(dump[i]);
        if (i == 11 && allow_a1 && !tag && addr < 0x100) continue;
        if (addr != 0 || tag) {
            const char *kind = (addr >> 48) == 0x5CA7 ? "CANARY" : (tag ? "TAGGED CAP" : "value");
            printf("      LEAK %-5s %s = 0x%016lx tag=%d (%s)\n", what, regname[i], addr, tag, kind);
            leaks++;
        }
    }
    return leaks;
}

static void report(const char *name, int ok)
{
    printf("[%s] %s : %s\n", ok ? "PASS" : "FAIL", name, ok ? "PASS" : "FAIL");
    if (ok) passed++; else failed++;
}

struct run { uint64_t ret; int ocalls, intrs, leaks; };

/* Drive one ECALL through our dumping stub, checking every exit. */
static struct run run_ecall(struct enclave_state *es, void *ms, int allow_a1_final)
{
    struct run r = {0, 0, 0, 0};
    for (;;) {
        memset(dump, 0, sizeof(dump));
        r.ret = regleak_cinvoke(es->code_cap, es->data_cap, ms, dump);
        if (r.ret == OCALL_MAGIC) {
            r.ocalls++;
            r.leaks += check_dump("ocall", 0);
            __ocall_dispatch(&ocall_buf);
            continue;
        }
        if (r.ret == TEE_INTR_MAGIC) {
            r.intrs++;
            r.leaks += check_dump("intr", 0);
            continue;
        }
        r.leaks += check_dump("exit", allow_a1_final);
        return r;
    }
}

static struct enclave_state *find_es(sgx_enclave_id_t eid)
{
    for (int i = 0; i < MAX_ENCLAVES; i++)
        if (__prism_enclaves[i].active && __prism_enclaves[i].otype == eid)
            return &__prism_enclaves[i];
    return NULL;
}

int main(int argc, char **argv)
{
    const char *path = argc > 1 ? argv[1] : "./regleak_enclave.so";
    sgx_enclave_id_t eid; sgx_launch_token_t tok = {0}; int upd = 0;
    setvbuf(stdout, NULL, _IONBF, 0);
    { struct sigaction sa = {0}; sa.sa_sigaction = on_sigprot; sa.sa_flags = SA_SIGINFO;
      sigaction(SIGPROT, &sa, NULL); sigaction(SIGSEGV, &sa, NULL); sigaction(SIGBUS, &sa, NULL); sigaction(SIGILL, &sa, NULL); }
    printf("=== PRISM register-leak test ===\n");
    if (sgx_create_enclave(path, 0, &tok, &upd, &eid, NULL) != SGX_SUCCESS) {
        fprintf(stderr, "create failed\n"); return 1;
    }
    struct enclave_state *es = find_es(eid);
    if (!es) { fprintf(stderr, "no enclave state\n"); return 1; }

    /* [1] normal return */
    {
        ms_ecall_canary_return_t ms = { ECALL_ECALL_CANARY_RETURN, 0, &ocall_buf };
        struct run r = run_ecall(es, &ms, 0);
        printf("    ret=0x%lx retval=%lu leaks=%d\n", r.ret, ms.retval, r.leaks);
        report("[1] normal texit: only a0 reaches the host", r.ret == 0 && ms.retval == 1 && r.leaks == 0);
    }
    /* [2] OCALL exit + resume */
    {
        ms_ecall_canary_ocall_t ms = { ECALL_ECALL_CANARY_OCALL, 0, &ocall_buf };
        struct run r = run_ecall(es, &ms, 0);
        printf("    ret=0x%lx retval=%lu ocalls=%d leaks=%d\n", r.ret, ms.retval, r.ocalls, r.leaks);
        report("[2] OCALL exit scrubbed, resume restores callee-saved + tag",
               r.ret == 0 && r.ocalls == 1 && ms.retval == 2 && r.leaks == 0);
    }
    /* [3] abort() */
    {
        ms_ecall_canary_abort_t ms = { ECALL_ECALL_CANARY_ABORT, 0, &ocall_buf };
        struct run r = run_ecall(es, &ms, 0);
        printf("    ret=0x%lx leaks=%d\n", r.ret, r.leaks);
        report("[3] abort() exit: only a0 (0xDEAD|caller) reaches the host",
               (r.ret >> 48) == 0xDEAD && r.leaks == 0);
    }
    /* [4] timer interrupt + resume: grow the spin until at least one
     * interrupt lands (QEMU: ~100 Hz timer). */
    {
        uint64_t expected = 1;                         /* tag(cs1) */
        int regs[] = {3,4,5,6,7,8,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31};
        for (unsigned i = 0; i < sizeof regs / sizeof regs[0]; i++) expected += canary_value(regs[i]);
        struct run r = {0,0,0,0}; uint64_t iters = 1UL << 22;
        int sum_ok = 1;
        for (int attempt = 0; attempt < 8; attempt++, iters <<= 1) {
            ms_ecall_canary_spin_t ms = { ECALL_ECALL_CANARY_SPIN, 0, &ocall_buf, iters };
            struct run rr = run_ecall(es, &ms, 0);
            r.ret = rr.ret; r.intrs += rr.intrs; r.leaks += rr.leaks;
            if (rr.ret != 0 || ms.retval != expected) sum_ok = 0;
            if (rr.intrs > 0) break;
        }
        printf("    ret=0x%lx interrupts=%d checksum=%s leaks=%d (last spin %lu iters)\n",
               r.ret, r.intrs, sum_ok ? "match" : "MISMATCH", r.leaks, iters);
        report("[4] timer exits scrubbed by the HMM, resume restores all GPRs + tag",
               r.intrs > 0 && sum_ok && r.leaks == 0);
    }
    /* [5] CHERI fault */
    {
        ms_ecall_canary_fault_t ms = { ECALL_ECALL_CANARY_FAULT, 0, &ocall_buf };
        struct run r = run_ecall(es, &ms, 1);
        uint64_t a1 = cheri_address_get(dump[11]);
        printf("    ret=0x%lx a1(mcause)=0x%lx leaks=%d\n", r.ret, a1, r.leaks);
        report("[5] fault exit scrubbed by the HMM (a1 = mcause only)",
               r.ret == TEE_FAULT_MAGIC && a1 == 0x1c && r.leaks == 0);
    }
    /* [6] enclave still usable through the normal urts path */
    {
        uint64_t rv = 0;
        sgx_status_t st = ecall_canary_return(eid, &rv);
        report("[6] enclave still usable via sgx_ecall after all exits", st == SGX_SUCCESS && rv == 1);
    }
    sgx_destroy_enclave(eid);
    printf("Summary: %d passed, %d failed\ncolours used: 1\n", passed, failed);
    printf(failed == 0 ? "=== ALL PASS ===\n" : "=== FAIL ===\n");
    return failed ? 1 : 0;
}
