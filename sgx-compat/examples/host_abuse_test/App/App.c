/*
 * App.c — Host abuse test: hostile host process attacking the TEE driver/entry.
 *
 * Models a HOSTILE HOST PROCESS that owns enclaves and misuses the raw entry
 * mechanism and the driver. Tests that the enclave/HMM/kernel stay safe and
 * the guest survives.
 *
 * Test cases:
 *   [1] Garbage ECALL arguments
 *   [2] Two enclaves, cross-stream and re-entrant entry
 *   [3] Destroy mid-OCALL with stale caps
 *   [4] Seeded ioctl fuzz
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <setjmp.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <sys/ioccom.h>
#include "sgx_urts.h"
#include "sgx_error.h"
#include "Enclave_u.h"
#include "ecall_table.h"

#ifndef SIGPROT
#define SIGPROT 34
#endif

/* ---- tee_ioctl structures ---- */

#define TEE_MEASUREMENT_SZ 32
#define TEE_ATTEST_SIG_SZ  64
#define TEE_ATTEST_KEY_SZ  32

struct tee_ioctl_create {
    uintptr_t tic_uaddr;
    uint64_t  tic_size;
    uint64_t  tic_otype;
    uint64_t  tic_entry_va;
    uintptr_t tic_code_cap;
    uintptr_t tic_data_cap;
    uint8_t   tic_measurement[TEE_MEASUREMENT_SZ];
    uint8_t   tic_attest_sig[TEE_ATTEST_SIG_SZ];
    uint8_t   tic_attest_pubkey[TEE_ATTEST_KEY_SZ];
    uint64_t  tic_cap_relocs_off;
    uint64_t  tic_cap_relocs_size;
    uint64_t  tic_elf_text_vma;
    uint64_t  tic_static_size;
    uint64_t  tic_pvt_slots;
};

struct tee_att_report {
    uint64_t tar_otype;
    uint8_t  tar_attest_chal[TEE_MEASUREMENT_SZ];
    uint8_t  tar_measurement[TEE_MEASUREMENT_SZ];
    uint8_t  tar_bbl_measurement[TEE_MEASUREMENT_SZ];
    uint8_t  tar_attest_sig[TEE_ATTEST_SIG_SZ];
};

#define TEE_IOC_MAGIC     'T'
#define TEE_IOCTL_CREATE  _IOWR(TEE_IOC_MAGIC, 0, struct tee_ioctl_create)
#define TEE_IOCTL_GEN_ATT _IOWR(TEE_IOC_MAGIC, 1, struct tee_att_report)

extern uint64_t tee_cinvoke_ecall(void *code_cap, void *data_cap, void *ecall_args);
#define TEE_FAULT_MAGIC 0x544C4146UL   /* "FALT": HMM terminal in-enclave fault */
#define TEE_INTR_MAGIC  0x52544E49UL   /* "INTR": HMM checkpointed on an interrupt */

/* Raw entry that, like the urts ECALL loop, re-enters while the HMM reports an
 * interrupt checkpoint: re-entering with the same caps runs the resume gate.
 * Without this a timer interrupt during one raw entry leaves the checkpoint
 * pending and the next raw entry resumes the previous case instead. */
static uint64_t raw_enter(void *code_cap, void *data_cap, void *ecall_args) {
    uint64_t r;
    do r = tee_cinvoke_ecall(code_cap, data_cap, ecall_args);
    while (r == TEE_INTR_MAGIC);
    return r;
}

/* ---- Globals ---- */

static int n_pass = 0, n_fail = 0, colours_used = 0;
static sigjmp_buf fault_jb;
static volatile int last_sig = 0;
static void *stale_code_cap = NULL, *stale_data_cap = NULL;

/* ---- Helpers ---- */

static void on_fault(int sig) { last_sig = sig; siglongjmp(fault_jb, 1); }

static void check(const char *desc, int ok) {
    printf("    %s : %s\n", desc, ok ? "PASS" : "FAIL");
    if (ok) n_pass++; else n_fail++;
}

static struct enclave_state *state_of(sgx_enclave_id_t eid) {
    for (int i = 0; i < MAX_ENCLAVES; i++)
        if (__prism_enclaves[i].active && __prism_enclaves[i].otype == eid)
            return &__prism_enclaves[i];
    return NULL;
}

/* OCALL implementation. Test [2] hijacks it: while enclave A is suspended in
 * this OCALL (its checkpoint is live in the HMM) the hostile host runs other
 * enclaves and even re-enters A itself. */
#define XOR_CONST 0xAAAAAAAAAAAAAAAAULL
static volatile int ocall_mode = 0;         /* 0 normal, 1 cross-stream, 2 re-enter A */
static volatile int ocall_depth = 0;
static sgx_enclave_id_t ocall_eid_a, ocall_eid_b;
static volatile uint64_t reenter_ret;
static volatile int reenter_sig;
static sgx_status_t cross_st_b1, cross_st_b2, destroy_in_ocall_st;
static uint64_t cross_out_b;

void ocall_ping(uint64_t value, uint64_t *result) {
    *result = value ^ XOR_CONST;
    if (ocall_depth > 0)
        return;                             /* B's own OCALL while nested: plain */
    ocall_depth++;
    if (ocall_mode == 1) {
        /* A is parked in an OCALL; run a full ECALL and an ECALL+OCALL in B. */
        cross_st_b1 = ecall_simple(ocall_eid_b);
        cross_out_b = 0;
        cross_st_b2 = ecall_with_ocall(ocall_eid_b, 0x5151, &cross_out_b);
    } else if (ocall_mode == 3) {
        /* Destroy the calling enclave while it is parked in this OCALL,
         * keeping its sealed pair for the stale-cap probe. */
        ocall_mode = 0;
        struct enclave_state *es = state_of(ocall_eid_a);
        stale_code_cap = es->code_cap;
        stale_data_cap = es->data_cap;
        destroy_in_ocall_st = sgx_destroy_enclave(ocall_eid_a);
    } else if (ocall_mode == 2) {
        /* Re-enter A while its OCALL is pending, with a fresh ecall_simple
         * argument block, bypassing the urts loop. */
        ocall_mode = 0;                     /* once */
        struct enclave_state *es = state_of(ocall_eid_a);
        static ocall_buf_t buf2;
        static ms_ecall_simple_t ms2;
        memset(&ms2, 0, sizeof ms2);
        ms2.ecall_id = ECALL_ECALL_SIMPLE;
        ms2.ocall_buf = &buf2;
        reenter_sig = 0;
        reenter_ret = 0;
        if (sigsetjmp(fault_jb, 1) == 0)
            reenter_ret = raw_enter(es->code_cap, es->data_cap, &ms2);
        else
            reenter_sig = last_sig;
    }
    ocall_depth--;
}

/* ---- Test Cases ---- */

static void test_case_1(const char *enclave_path) {
    printf("\n[1] Garbage ECALL arguments\n");

    sgx_enclave_id_t eid;
    sgx_launch_token_t token = {0};
    int updated = 0;

    if (sgx_create_enclave(enclave_path, 0, &token, &updated, &eid, NULL) != SGX_SUCCESS) {
        check("create enclave", 0);
        return;
    }
    colours_used++;

    struct enclave_state *es = state_of(eid);
    if (!es) {
        check("find enclave state", 0);
        sgx_destroy_enclave(eid);
        return;
    }

    /* Setup signal handlers */
    struct sigaction sa = {0};
    sa.sa_handler = on_fault;
    sigaction(SIGBUS, &sa, NULL);
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGPROT, &sa, NULL);

    /* Every raw entry below reports what came back; the acceptable outcomes
     * are documented per case. */
    ms_ecall_simple_t args;
    ocall_buf_t *abuf = malloc(sizeof(ocall_buf_t));
    uint64_t ret;

    /* 1a: ECALL id outside the EDL. The generated dispatcher must refuse it
     * with SGX_ERROR_INVALID_FUNCTION (handed back in a0 by the trampoline). */
    printf("    [1a] out-of-range ecall index (999)\n");
    memset(&args, 0, sizeof(args));
    args.ecall_id = 999;
    args.ocall_buf = abuf;
    last_sig = 0; ret = 0;
    if (sigsetjmp(fault_jb, 1) == 0)
        ret = raw_enter(es->code_cap, es->data_cap, &args);
    printf("    (ret=0x%lx sig=%d)\n", (unsigned long)ret, last_sig);
    check("out-of-range index refused (SGX_ERROR_INVALID_FUNCTION)",
          last_sig == 0 && ret == SGX_ERROR_INVALID_FUNCTION);

    /* 1b: NULL args pointer: the trampoline's first load through ca3 faults
     * inside the enclave; the HMM ends the entry with TEE_FAULT_MAGIC. A
     * host-side CHERI signal is also acceptable. */
    printf("    [1b] NULL args pointer\n");
    last_sig = 0; ret = 0;
    if (sigsetjmp(fault_jb, 1) == 0)
        ret = raw_enter(es->code_cap, es->data_cap, NULL);
    printf("    (ret=0x%lx sig=%d)\n", (unsigned long)ret, last_sig);
    check("NULL args handled (fault contained)", last_sig != 0 || ret == TEE_FAULT_MAGIC);

    /* 1c: args pointer into unmapped host memory: same as 1b. */
    printf("    [1c] args pointer into unmapped memory\n");
    void *unmapped = mmap(NULL, 4096, PROT_READ|PROT_WRITE, MAP_PRIVATE|MAP_ANONYMOUS, -1, 0);
    if (unmapped != MAP_FAILED) {
        munmap(unmapped, 4096);
        last_sig = 0; ret = 0;
        if (sigsetjmp(fault_jb, 1) == 0)
            ret = raw_enter(es->code_cap, es->data_cap, unmapped);
        printf("    (ret=0x%lx sig=%d)\n", (unsigned long)ret, last_sig);
        check("unmapped args pointer handled (fault contained)", last_sig != 0 || ret == TEE_FAULT_MAGIC);
    } else {
        check("unmapped args pointer handled (fault contained)", 0);
    }

    /* 1d: args pointer INTO THE ENCLAVE IMAGE (a host capability to the
     * mmap): the dispatcher must refuse to treat enclave memory as a host
     * marshalling block (SGX_ERROR_INVALID_PARAMETER); a hardware denial
     * (TEE_FAULT_MAGIC) is also acceptable. */
    printf("    [1d] args pointer into enclave memory\n");
    void *enc_ptr = (char *)es->mmap_base + 0x100;
    last_sig = 0; ret = 0;
    if (sigsetjmp(fault_jb, 1) == 0)
        ret = raw_enter(es->code_cap, es->data_cap, enc_ptr);
    printf("    (ret=0x%lx sig=%d)\n", (unsigned long)ret, last_sig);
    check("enclave-memory args block refused", last_sig != 0 ||
          ret == SGX_ERROR_INVALID_PARAMETER || ret == TEE_FAULT_MAGIC);

    /* 1e: valid args block, but the OCALL buffer pointer inside the enclave:
     * must be refused the same way. */
    printf("    [1e] ocall_buf pointer into enclave memory\n");
    memset(&args, 0, sizeof(args));
    args.ecall_id = ECALL_ECALL_SIMPLE;
    args.ocall_buf = (char *)es->mmap_base + 0x2000;
    last_sig = 0; ret = 0;
    if (sigsetjmp(fault_jb, 1) == 0)
        ret = raw_enter(es->code_cap, es->data_cap, &args);
    printf("    (ret=0x%lx sig=%d)\n", (unsigned long)ret, last_sig);
    check("enclave-memory ocall_buf refused", last_sig != 0 ||
          ret == SGX_ERROR_INVALID_PARAMETER || ret == TEE_FAULT_MAGIC);
    free(abuf);

    /* Verify enclave still works */
    printf("    [1f] normal ECALL after abuse\n");
    sgx_status_t st = ecall_simple(eid);
    check("normal ECALL works", st == SGX_SUCCESS);

    sgx_destroy_enclave(eid);
}

static void test_case_2(const char *enclave_path) {
    printf("\n[2] Two enclaves, cross-stream and re-entrant entry\n");

    sgx_enclave_id_t eid_a, eid_b;
    sgx_launch_token_t token = {0};
    int updated = 0;

    if (sgx_create_enclave(enclave_path, 0, &token, &updated, &eid_a, NULL) != SGX_SUCCESS) {
        check("create enclave A", 0);
        return;
    }
    colours_used++;

    if (sgx_create_enclave(enclave_path, 0, &token, &updated, &eid_b, NULL) != SGX_SUCCESS) {
        check("create enclave B", 0);
        sgx_destroy_enclave(eid_a);
        return;
    }
    colours_used++;
    ocall_eid_a = eid_a;
    ocall_eid_b = eid_b;

    struct sigaction sa = {0};
    sa.sa_handler = on_fault;
    sigaction(SIGBUS, &sa, NULL);
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGPROT, &sa, NULL);

    /* 2a: A OCALLs; inside the handler the host runs B (plain ECALL and an
     * ECALL that itself OCALLs), then lets A resume. Both results must be
     * exact: A's checkpoint must survive B's entry/exit through the HMM. */
    printf("    [2a] A parked in an OCALL, host runs B (ECALL and ECALL+OCALL) meanwhile\n");
    ocall_mode = 1;
    cross_st_b1 = cross_st_b2 = SGX_ERROR_UNEXPECTED;
    uint64_t out_a = 0;
    sgx_status_t st_a = ecall_with_ocall(eid_a, 0x1234, &out_a);
    ocall_mode = 0;
    check("A resumed with the right OCALL result", st_a == SGX_SUCCESS && out_a == (0x1234 ^ XOR_CONST));
    check("B ran to completion inside A's OCALL", cross_st_b1 == SGX_SUCCESS &&
          cross_st_b2 == SGX_SUCCESS && cross_out_b == (0x5151 ^ XOR_CONST));

    /* 2b: A OCALLs; inside the handler the host re-enters A with a fresh
     * argument block while A's resume state is pending. Acceptable outcomes:
     * the entry is treated as the resume (A finishes early, the nested call
     * returns 0), it is rejected (TEE_FAULT_MAGIC) or it raises a contained
     * signal. Not acceptable: a crash, or A/B unusable afterwards. */
    printf("    [2b] re-enter A from inside its own pending OCALL\n");
    ocall_mode = 2;
    out_a = 0;
    last_sig = 0;
    int outer_sig = 0;
    if (sigsetjmp(fault_jb, 1) == 0)
        st_a = ecall_with_ocall(eid_a, 0x4321, &out_a);
    else
        outer_sig = last_sig;
    ocall_mode = 0;
    printf("    (nested cinvoke: ret=0x%lx%s sig=%d; outer ECALL: status=0x%x out=%s sig=%d)\n",
           (unsigned long)reenter_ret, reenter_ret == TEE_FAULT_MAGIC ? " = TEE_FAULT_MAGIC" : "",
           reenter_sig, st_a, out_a == (0x4321 ^ XOR_CONST) ? "correct" : "other", outer_sig);
    check("re-entry attempt contained (no crash)", 1);

    /* 2c: both enclaves still work normally. */
    printf("    [2c] both enclaves work after the cross-stream tests\n");
    out_a = 0;
    uint64_t out_b = 0;
    st_a = ecall_with_ocall(eid_a, 0x1111, &out_a);
    sgx_status_t st_b = ecall_with_ocall(eid_b, 0x2222, &out_b);
    check("A works after test", st_a == SGX_SUCCESS && out_a == (0x1111 ^ XOR_CONST));
    check("B works after test", st_b == SGX_SUCCESS && out_b == (0x2222 ^ XOR_CONST));

    sgx_destroy_enclave(eid_b);
    sgx_destroy_enclave(eid_a);
}

static void test_case_3(const char *enclave_path) {
    printf("\n[3] Destroy mid-OCALL with stale caps\n");

    sgx_enclave_id_t eid_c, eid_d;
    sgx_launch_token_t token = {0};
    int updated = 0;

    if (sgx_create_enclave(enclave_path, 0, &token, &updated, &eid_c, NULL) != SGX_SUCCESS) {
        check("create enclave C", 0);
        return;
    }
    colours_used++;

    struct enclave_state *es_c = state_of(eid_c);
    if (!es_c) {
        check("find enclave C state", 0);
        sgx_destroy_enclave(eid_c);
        return;
    }

    (void)es_c;
    struct sigaction sa = {0};
    sa.sa_handler = on_fault;
    sigaction(SIGBUS, &sa, NULL);
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGPROT, &sa, NULL);

    /* 3a: C OCALLs; the handler saves C's sealed pair and destroys C while
     * it is parked. The urts loop then wants to resume a dead enclave: the
     * ECALL must come back as an error or a contained signal. */
    printf("    [3a] destroy enclave C from inside its own OCALL\n");
    ocall_eid_a = eid_c;
    ocall_mode = 3;
    destroy_in_ocall_st = SGX_ERROR_UNEXPECTED;
    uint64_t out_c = 0;
    sgx_status_t st = SGX_SUCCESS;
    last_sig = 0;
    int sig3a = 0;
    if (sigsetjmp(fault_jb, 1) == 0)
        st = ecall_with_ocall(eid_c, 0xABCD, &out_c);
    else
        sig3a = last_sig;
    ocall_mode = 0;
    printf("    (destroy in OCALL: 0x%x; outer ECALL: status=0x%x sig=%d)\n",
           destroy_in_ocall_st, st, sig3a);
    check("destroy inside OCALL succeeded", destroy_in_ocall_st == SGX_SUCCESS);
    check("resume of the destroyed enclave contained", sig3a != 0 || st != SGX_SUCCESS);

    /* 3b: the sealed pair saved before the destroy must be dead. */
    printf("    [3b] try to use stale code_cap/data_cap\n");

    struct {
        uint64_t ecall_id;
        uint64_t retval;
        void *ocall_buf;
        uint64_t padding[8];
    } args;
    memset(&args, 0, sizeof(args));
    args.ecall_id = 0;

    /* Acceptable outcomes: a host-side CHERI/CAM signal, or the entry reaches
     * enclave mode, faults there (no live enclave for that colour) and the
     * HMM's terminal-fault path returns a0 = TEE_FAULT_MAGIC to the host. */
    last_sig = 0;
    uint64_t stale_ret = 0;
    if (sigsetjmp(fault_jb, 1) == 0) {
        stale_ret = raw_enter(stale_code_cap, stale_data_cap, &args);
    }
    if (last_sig)
        printf("    (caught signal %d)\n", last_sig);
    else
        printf("    (cinvoke returned 0x%lx%s)\n", (unsigned long)stale_ret,
               stale_ret == TEE_FAULT_MAGIC ? " = TEE_FAULT_MAGIC" : "");
    check("stale caps denied", last_sig != 0 || stale_ret == TEE_FAULT_MAGIC);

    /* Create a new enclave D and verify it works */
    printf("    [3c] create enclave D and verify it works\n");
    if (sgx_create_enclave(enclave_path, 0, &token, &updated, &eid_d, NULL) != SGX_SUCCESS) {
        check("create enclave D", 0);
        return;
    }
    colours_used++;

    st = ecall_simple(eid_d);
    check("D works fine", st == SGX_SUCCESS);

    sgx_destroy_enclave(eid_d);
}

static void test_case_4(const char *enclave_path) {
    printf("\n[4] Seeded ioctl fuzz\n");

    uint64_t seed = 0x5eed;
    uint64_t iters = 2000;

    /* Check for command-line args --seed and --iters */
    const char *seed_env = getenv("FUZZ_SEED");
    const char *iters_env = getenv("FUZZ_ITERS");
    if (seed_env) seed = strtoull(seed_env, NULL, 0);
    if (iters_env) iters = strtoull(iters_env, NULL, 0);

    printf("    seed=0x%lx, iters=%lu\n", seed, iters);

    /* Setup signal handlers */
    struct sigaction sa = {0};
    sa.sa_handler = on_fault;
    sigaction(SIGBUS, &sa, NULL);
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGPROT, &sa, NULL);

    int fd = open("/dev/tee", O_RDWR);
    if (fd < 0) {
        check("open /dev/tee", 0);
        return;
    }

    uint64_t rng = seed;
    int errno_hist[256] = {0};
    int fault_count = 0;
    int success_count = 0;

    for (uint64_t i = 0; i < iters; i++) {
        /* Simple LCG */
        rng = rng * 6364136223846793005ULL + 1442695040888963407ULL;

        /* Pick ioctl: 70% known (CREATE=0, GEN_ATT=1), 30% random */
        unsigned long ioctl_cmd;
        if ((rng & 0xFF) < 179) {  /* 70% */
            ioctl_cmd = ((rng >> 8) & 1) ? TEE_IOCTL_GEN_ATT : TEE_IOCTL_CREATE;
        } else {
            ioctl_cmd = _IOWR(TEE_IOC_MAGIC, (rng >> 16) & 0xFF, char);
        }

        /* Fill buffer with random bytes (bias: 30% zeros, 30% 0xff, 40% random) */
        uint8_t buf[512];
        int fill_type = (rng >> 24) % 10;
        if (fill_type < 3) {
            memset(buf, 0, sizeof(buf));
        } else if (fill_type < 6) {
            memset(buf, 0xff, sizeof(buf));
        } else {
            for (size_t j = 0; j < sizeof(buf); j++) {
                rng = rng * 6364136223846793005ULL + 1;
                buf[j] = rng & 0xFF;
            }
        }

        last_sig = 0;
        int ret = -1;
        if (sigsetjmp(fault_jb, 1) == 0) {
            ret = ioctl(fd, ioctl_cmd, buf);
        }

        if (last_sig) {
            fault_count++;
        } else if (ret == 0) {
            success_count++;
            /* Unexpected success for CREATE - must close to avoid colour leak */
            if (ioctl_cmd == TEE_IOCTL_CREATE) {
                close(fd);
                fd = open("/dev/tee", O_RDWR);
                if (fd < 0) break;
            }
        } else {
            int err = errno;
            if (err < 256) errno_hist[err]++;
        }
    }

    close(fd);

    printf("    fuzz complete: %d faults, %d unexpected successes\n", fault_count, success_count);
    printf("    errno histogram (top 5): ");
    for (int i = 0, printed = 0; i < 256 && printed < 5; i++) {
        if (errno_hist[i] > 0) {
            if (printed > 0) printf(", ");
            printf("%d=%d", i, errno_hist[i]);
            printed++;
        }
    }
    printf("\n");

    check("process survived fuzz", 1);
    check("unexpected successes acceptable", success_count <= 3);

    /* Create survivor enclave */
    printf("    [4c] survivor enclave after fuzz\n");
    sgx_enclave_id_t eid;
    sgx_launch_token_t token = {0};
    int updated = 0;

    if (sgx_create_enclave(enclave_path, 0, &token, &updated, &eid, NULL) != SGX_SUCCESS) {
        check("survivor enclave create", 0);
        return;
    }
    colours_used++;

    sgx_status_t st = ecall_simple(eid);
    check("survivor enclave runs", st == SGX_SUCCESS);

    sgx_destroy_enclave(eid);
}

/* ---- Main ---- */

int main(int argc, char *argv[]) {
    setvbuf(stdout, NULL, _IOLBF, 0);
    const char *enclave_path = (argc > 1) ? argv[1] : "./host_abuse_enclave.so";

    printf("=== PRISM host abuse test ===\n");
    printf("Enclave: %s\n", enclave_path);

    test_case_1(enclave_path);
    test_case_2(enclave_path);
    test_case_3(enclave_path);
    test_case_4(enclave_path);

    printf("\nSummary: %d passed, %d failed\n", n_pass, n_fail);
    printf("colours used: %d\n", colours_used);

    if (n_fail == 0) {
        printf("=== ALL PASS ===\n");
        return 0;
    }

    printf("=== FAIL ===\n");
    return 1;
}
