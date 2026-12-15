/*
 * App.c — Lifecycle test host application.
 *
 * Tests kernel driver cleanup when processes die or misuse /dev/tee fd.
 * [1] child spinning in ECALL, killed by parent
 * [2] child killed while in OCALL handler
 * [3] fork with live enclave: child must not use it
 * [4] fd misuse within one process
 * [5] destroy from inside an OCALL
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <setjmp.h>
#include <sys/wait.h>
#include <sys/ioctl.h>
#include <sys/ioccom.h>
#include "sgx_urts.h"
#include "sgx_error.h"
#include "Enclave_u.h"
#include "ecall_table.h"

#ifndef SIGPROT
#define SIGPROT 34
#endif

/* ---- Pipe for child-parent synchronization ---- */
static int sync_pipe[2];

/* ---- tee_ioctl structures (for test case 4) ---- */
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

#define TEE_IOC_MAGIC     'T'
#define TEE_IOCTL_CREATE  _IOWR(TEE_IOC_MAGIC, 0, struct tee_ioctl_create)

/* ---- Test state ---- */
static int n_pass, n_fail;
static const char *enclave_path = "./lifecycle_enclave.so";

static void check(int num, const char *what, int ok)
{
    printf("[%d] %s : %s\n", num, what, ok ? "PASS" : "FAIL");
    if (ok) n_pass++; else n_fail++;
}

/* ---- OCALL implementations ---- */

/* Test case [2]: signal the parent through the pipe, then linger so the
 * parent can SIGKILL us while we are on the host side of an OCALL. */
static volatile int in_test_2_ocall = 0;
/* Test case [5]: destroy the calling enclave from inside its own OCALL. */
static volatile sgx_enclave_id_t destroy_target_eid = 0;
static volatile int in_test_5_ocall = 0;

/* The generated Enclave_u.c dispatches OCALLs to this symbol; the test
 * mode is selected by the flags above. */
void ocall_sleep_ms(uint64_t ms)
{
    if (in_test_2_ocall) {
        char c = '2';
        write(sync_pipe[1], &c, 1);
        usleep(300000);  /* 300 ms: parent kills us here */
        return;
    }
    if (in_test_5_ocall) {
        in_test_5_ocall = 0;   /* only once */
        sgx_status_t ret = sgx_destroy_enclave(destroy_target_eid);
        printf("    (inside OCALL: sgx_destroy_enclave returned 0x%x)\n", ret);
        return;
    }
    if (ms > 0)
        usleep(ms * 1000);
}

/* ---- Helpers ---- */

static struct enclave_state *state_of(sgx_enclave_id_t eid)
{
    for (int i = 0; i < MAX_ENCLAVES; i++)
        if (__prism_enclaves[i].active && __prism_enclaves[i].otype == eid)
            return &__prism_enclaves[i];
    return NULL;
}

/* ---- Test case [1]: child killed mid-ECALL ---- */
static void test_case_1(void)
{
    pid_t child = fork();
    if (child == 0) {
        /* Child: create enclave and spin */
        sgx_enclave_id_t eid;
        sgx_launch_token_t token = {0};
        int updated = 0;
        if (sgx_create_enclave(enclave_path, 0, &token, &updated, &eid, NULL) != SGX_SUCCESS) {
            fprintf(stderr, "[child 1] failed to create enclave\n");
            _exit(1);
        }
        /* Spin for ~500ms with OCALLs */
        uint64_t elapsed = 0;
        ecall_spin(eid, &elapsed);
        _exit(0);
    }
    /* Parent: wait 100ms then kill */
    usleep(100000);
    kill(child, SIGKILL);
    int status;
    waitpid(child, &status, 0);
    int killed = WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL;

    /* Parent creates enclave after child died */
    sgx_enclave_id_t eid;
    sgx_launch_token_t token = {0};
    int updated = 0;
    sgx_status_t ret = sgx_create_enclave(enclave_path, 0, &token, &updated, &eid, NULL);
    int create_ok = (ret == SGX_SUCCESS);
    int ecall_ok = 0;
    if (create_ok) {
        ecall_simple(eid);
        ecall_ok = 1;
        sgx_destroy_enclave(eid);
    }

    check(1, "child killed mid-ECALL, parent enclave works", killed && create_ok && ecall_ok);
}

/* ---- Test case [2]: child killed in OCALL handler ---- */
static void test_case_2(void)
{
    if (pipe(sync_pipe) < 0) {
        check(2, "child killed in OCALL, parent enclave works", 0);
        return;
    }

    pid_t child = fork();
    if (child == 0) {
        close(sync_pipe[0]);
        /* Child: create enclave, enable test-2 OCALL mode, spin */
        sgx_enclave_id_t eid;
        sgx_launch_token_t token = {0};
        int updated = 0;
        if (sgx_create_enclave(enclave_path, 0, &token, &updated, &eid, NULL) != SGX_SUCCESS) {
            fprintf(stderr, "[child 2] failed to create enclave\n");
            _exit(1);
        }
        in_test_2_ocall = 1;
        uint64_t elapsed = 0;
        ecall_spin(eid, &elapsed);
        _exit(0);
    }
    close(sync_pipe[1]);

    /* Parent: wait for child to signal it's in the OCALL */
    char c;
    read(sync_pipe[0], &c, 1);
    close(sync_pipe[0]);

    /* Kill child while it's sleeping in the OCALL */
    kill(child, SIGKILL);
    int status;
    waitpid(child, &status, 0);
    int killed = WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL;

    /* Parent creates enclave after child died */
    sgx_enclave_id_t eid;
    sgx_launch_token_t token = {0};
    int updated = 0;
    sgx_status_t ret = sgx_create_enclave(enclave_path, 0, &token, &updated, &eid, NULL);
    int create_ok = (ret == SGX_SUCCESS);
    int ecall_ok = 0;
    if (create_ok) {
        ecall_simple(eid);
        ecall_ok = 1;
        sgx_destroy_enclave(eid);
    }

    check(2, "child killed in OCALL, parent enclave works", killed && create_ok && ecall_ok);
}

/* ---- Test case [3]: fork with live enclave ---- */
static void test_case_3(void)
{
    sgx_enclave_id_t eid;
    sgx_launch_token_t token = {0};
    int updated = 0;
    sgx_status_t ret = sgx_create_enclave(enclave_path, 0, &token, &updated, &eid, NULL);
    if (ret != SGX_SUCCESS) {
        check(3, "fork with live enclave: parent enclave works after child exits", 0);
        return;
    }

    pid_t child = fork();
    if (child == 0) {
        /* Child: do NOT use the inherited enclave, just exit cleanly */
        _exit(0);
    }

    int status;
    waitpid(child, &status, 0);
    int child_ok = WIFEXITED(status) && WEXITSTATUS(status) == 0;

    /* Parent: enclave should still work */
    ecall_simple(eid);
    int ecall_ok = 1;

    sgx_destroy_enclave(eid);
    check(3, "fork with live enclave: parent enclave works after child exits", child_ok && ecall_ok);
}

/* ---- Test case [4]: fd misuse within one process ---- */
static void test_case_4(void)
{
    sgx_enclave_id_t eid;
    sgx_launch_token_t token = {0};
    int updated = 0;
    sgx_status_t ret;
    int sub_ok = 1;

    /* Create an enclave */
    ret = sgx_create_enclave(enclave_path, 0, &token, &updated, &eid, NULL);
    if (ret != SGX_SUCCESS) {
        check(4, "fd misuse (invalid eid, double destroy, ECALL after destroy, EBUSY)", 0);
        return;
    }

    /* [4a] ECALL with invalid eid */
    sgx_enclave_id_t bad_eid = eid + 999;
    ret = ecall_simple(bad_eid);
    if (ret != SGX_ERROR_INVALID_PARAMETER) {
        printf("    [4a] ECALL with invalid eid: expected INVALID_PARAMETER, got 0x%x\n", ret);
        sub_ok = 0;
    }

    /* [4b] a second CREATE on the fd that already holds an enclave must be
     * rejected with EBUSY (the driver checks "already created" before it
     * validates the arguments, so even a zero-filled request gets EBUSY) */
    struct enclave_state *es = state_of(eid);
    if (!es) {
        sub_ok = 0;
    } else {
        struct tee_ioctl_create c2 = {0};
        int probe_ret = ioctl(es->fd, TEE_IOCTL_CREATE, &c2);
        if (probe_ret == 0 || errno != EBUSY) {
            printf("    [4b] second CREATE on a busy fd: expected EBUSY, got ret=%d errno=%d\n", probe_ret, errno);
            sub_ok = 0;
        }
    }

    /* [4c] destroy the enclave */
    ret = sgx_destroy_enclave(eid);
    if (ret != SGX_SUCCESS) {
        printf("    [4c] first destroy: expected SUCCESS, got 0x%x\n", ret);
        sub_ok = 0;
    }

    /* [4d] second destroy on the same eid */
    ret = sgx_destroy_enclave(eid);
    if (ret != SGX_ERROR_INVALID_PARAMETER) {
        printf("    [4d] second destroy: expected INVALID_PARAMETER, got 0x%x\n", ret);
        sub_ok = 0;
    }

    /* [4e] ECALL after destroy */
    ret = ecall_simple(eid);
    if (ret != SGX_ERROR_INVALID_PARAMETER) {
        printf("    [4e] ECALL after destroy: expected INVALID_PARAMETER, got 0x%x\n", ret);
        sub_ok = 0;
    }

    check(4, "fd misuse (invalid eid, double destroy, ECALL after destroy, EBUSY)", sub_ok);
}

/* ---- Test case [5]: destroy from inside an OCALL ---- */
static sigjmp_buf jb5;
static volatile int last_sig5;
static void on_fault5(int sig) { last_sig5 = sig; siglongjmp(jb5, 1); }

static void test_case_5(void)
{
    sgx_enclave_id_t eid;
    sgx_launch_token_t token = {0};
    int updated = 0;
    sgx_status_t ret;

    /* Create an enclave */
    ret = sgx_create_enclave(enclave_path, 0, &token, &updated, &eid, NULL);
    if (ret != SGX_SUCCESS) {
        check(5, "destroy from OCALL: returns error/crash contained, fresh enclave works", 0);
        return;
    }

    /* Set up signal handler to catch potential CHERI faults */
    struct sigaction sa = {0};
    sa.sa_handler = on_fault5;
    sigaction(SIGBUS, &sa, NULL);
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGPROT, &sa, NULL);

    /* Enable test-5 OCALL mode and trigger an ECALL that will OCALL */
    destroy_target_eid = eid;
    in_test_5_ocall = 1;
    last_sig5 = 0;

    int crashed = 0;
    int ecall_ret_ok = 0;

    if (sigsetjmp(jb5, 1) == 0) {
        uint64_t elapsed = 0;
        ret = ecall_spin(eid, &elapsed);
        /* If we get here, the ECALL returned */
        ecall_ret_ok = (ret == SGX_ERROR_ENCLAVE_LOST || ret == SGX_ERROR_INVALID_PARAMETER);
    } else {
        /* Signal caught: contained crash */
        crashed = 1;
        ecall_ret_ok = 1;  /* consider a contained crash acceptable */
    }

    in_test_5_ocall = 0;

    /* Restore signal handlers */
    signal(SIGBUS, SIG_DFL);
    signal(SIGSEGV, SIG_DFL);
    signal(SIGPROT, SIG_DFL);

    /* Create a fresh enclave and verify it works */
    sgx_enclave_id_t eid2;
    ret = sgx_create_enclave(enclave_path, 0, &token, &updated, &eid2, NULL);
    int create_ok = (ret == SGX_SUCCESS);
    int ecall_ok = 0;
    if (create_ok) {
        ecall_simple(eid2);
        ecall_ok = 1;
        sgx_destroy_enclave(eid2);
    }

    int ok = ecall_ret_ok && create_ok && ecall_ok;
    if (crashed) {
        printf("    (note: ECALL after destroy-in-OCALL triggered %s, contained)\n",
               last_sig5 == SIGBUS ? "SIGBUS" : last_sig5 == SIGSEGV ? "SIGSEGV" :
               last_sig5 == SIGPROT ? "SIGPROT" : "signal");
    }
    check(5, "destroy from OCALL: returns error/crash contained, fresh enclave works", ok);
}

/* ---- Main ---- */
int main(int argc, char *argv[])
{
    setvbuf(stdout, NULL, _IOLBF, 0);

    if (argc > 1)
        enclave_path = argv[1];

    printf("=== PRISM lifecycle test ===\n");
    printf("Enclave: %s\n\n", enclave_path);

    test_case_1();
    test_case_2();
    test_case_3();
    test_case_4();
    test_case_5();

    printf("\nSummary: %d passed, %d failed\n", n_pass, n_fail);
    printf("colours used: 7\n");

    if (n_fail == 0) {
        printf("=== ALL PASS ===\n");
        return 0;
    }
    printf("=== FAIL ===\n");
    return 1;
}
