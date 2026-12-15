/*
 * App.c — remote-attestation test (E11), guest side.
 *
 * Creates an enclave and asks the HMM, through /dev/tee, for an attestation
 * report with a fresh random challenge. Every field of the report is printed
 * in hex ("ATTEST key=value" lines) so that utils_script/verify_attestation.py
 * can check it on the host:
 *
 *   - measurement == SHA-256 of the bytes the URTS dumps with
 *     SGX_URTS_DUMP_MEASURED (reproducible offline from the enclave file);
 *   - the Ed25519 signature verifies under the HMM public key over
 *     SHA-256(otype || challenge || measurement || HMM measurement);
 *   - the HMM measurement == SHA-256 of the firmware's [_ftext, _etext).
 *
 * The checks that need no cryptography are done here:
 *   [1] a report for the fd's own enclave succeeds and its signature is non-zero
 *   [2] the measurement in the report equals the one returned at create
 *   [3] a different challenge gives a different signature (challenge is bound)
 *   [4] the same challenge again gives the same signature (Ed25519 is deterministic)
 *   [5] the HMM measurement is the same in every report (one firmware)
 *   [6] a second enclave from the same file has the same measurement and its
 *       own otype in its report
 *   [7] both enclaves can be entered
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <sys/ioctl.h>
#include <sys/ioccom.h>
#include "sgx_urts.h"
#include "sgx_error.h"
#include "Enclave_u.h"
#include "ecall_table.h"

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

int main(int argc, char *argv[])
{
    const char *enclave_path = (argc > 1) ? argv[1] : "./attest_enclave.so";
    sgx_launch_token_t token = {0};
    int updated = 0;
    sgx_enclave_id_t eid1, eid2;

    printf("=== PRISM attestation test ===\n");

    if (sgx_create_enclave(enclave_path, 0, &token, &updated, &eid1, NULL) != SGX_SUCCESS) {
        fprintf(stderr, "failed to create enclave 1\n");
        return 1;
    }
    struct enclave_state *es1 = state_of(eid1);
    printf("Enclave 1 created (eid=0x%lx)\n", (unsigned long)eid1);
    hex_line("create_measurement", es1->measurement, TEE_MEASUREMENT_SZ);

    uint8_t chal_a[TEE_MEASUREMENT_SZ], chal_b[TEE_MEASUREMENT_SZ];
    arc4random_buf(chal_a, sizeof(chal_a));
    arc4random_buf(chal_b, sizeof(chal_b));

    struct tee_att_report r1, r2, r3;

    /* [1] report for the fd's own enclave */
    int ok = get_report(es1, chal_a, &r1, 1) == 0;
    check("[1] report for own enclave, non-zero signature",
          ok && !is_zero(r1.tar_attest_sig, TEE_ATTEST_SIG_SZ) &&
          !is_zero(es1->attest_pubkey, TEE_ATTEST_KEY_SZ));
    if (!ok) { printf("=== FAIL ===\n"); return 1; }

    /* [2] measurement matches the one returned at create */
    check("[2] report measurement == create measurement",
          memcmp(r1.tar_measurement, es1->measurement, TEE_MEASUREMENT_SZ) == 0);

    /* [3] different challenge -> different signature */
    ok = get_report(es1, chal_b, &r2, 1) == 0;
    check("[3] different challenge -> different signature",
          ok && memcmp(r1.tar_attest_sig, r2.tar_attest_sig, TEE_ATTEST_SIG_SZ) != 0);

    /* [4] same challenge -> same signature */
    ok = get_report(es1, chal_a, &r3, 0) == 0;
    check("[4] same challenge -> same signature",
          ok && memcmp(r1.tar_attest_sig, r3.tar_attest_sig, TEE_ATTEST_SIG_SZ) == 0);

    /* [5] one firmware -> one HMM measurement */
    check("[5] HMM measurement identical across reports",
          !is_zero(r1.tar_bbl_measurement, TEE_MEASUREMENT_SZ) &&
          memcmp(r1.tar_bbl_measurement, r2.tar_bbl_measurement, TEE_MEASUREMENT_SZ) == 0);

    /* [6] a second enclave from the same file */
    if (sgx_create_enclave(enclave_path, 0, &token, &updated, &eid2, NULL) != SGX_SUCCESS) {
        fprintf(stderr, "failed to create enclave 2\n");
        return 1;
    }
    struct enclave_state *es2 = state_of(eid2);
    printf("Enclave 2 created (eid=0x%lx)\n", (unsigned long)eid2);
    struct tee_att_report r4;
    ok = get_report(es2, chal_a, &r4, 1) == 0;
    check("[6] second enclave: same measurement, own otype, different signature",
          ok && eid2 != eid1 && r4.tar_otype == eid2 &&
          memcmp(r4.tar_measurement, es1->measurement, TEE_MEASUREMENT_SZ) == 0 &&
          memcmp(r4.tar_attest_sig, r1.tar_attest_sig, TEE_ATTEST_SIG_SZ) != 0);

    /* [7] both enclaves run */
    uint8_t data[] = "attest";
    sgx_status_t s1 = my_ecall(eid1, data, sizeof(data));
    sgx_status_t s2 = my_ecall(eid2, data, sizeof(data));
    check("[7] both enclaves entered", s1 == SGX_SUCCESS && s2 == SGX_SUCCESS);

    sgx_destroy_enclave(eid2);
    sgx_destroy_enclave(eid1);

    printf("Summary: %d passed, %d failed\n", n_pass, n_fail);
    if (n_fail == 0) { printf("=== ALL PASS ===\n"); return 0; }
    printf("=== FAIL ===\n");
    return 1;
}
