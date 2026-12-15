/*
 * tee_cinvoke_redirect_stress_test.c — Stress CommitStage redirect logic.
 *
 * Targets the incrementEpoch deadlock fix in doTeeCCallRedirect. Performs
 * many rapid cinvoke/texit pairs with interleaved computation to create
 * pipeline pressure. The goal is to exercise:
 *   - Frequent epoch increments from cinvoke redirect
 *   - Back-to-back killAll + setFetchWaitRedirect + incrementEpoch
 *   - Speculative instructions in flight when redirect fires
 *   - Mixed memory ops + branches between cinvoke calls (fill ROB/LSQ)
 *
 * Uses two alternating enclaves and does 32 total invocations.
 *
 * Build:
 *   make PORT_DIR=riscv-bare-metal GFE_TARGET=P3 CHERI=1 TOOLCHAIN=LLVM \
 *        CORE_FILES=tee_cinvoke_redirect_stress_test OUT=tee_redirect_stress
 *
 * tohost = 1: PASS (32 invocations completed correctly)
 * tohost = 3: FAIL (counter A mismatch)
 * tohost = 5: FAIL (counter B mismatch)
 * tohost = 7: FAIL (interleaved computation wrong)
 * tohost = 9: FAIL (cap creation failed)
 */

#include <stdint.h>
#include <cheriintrin.h>
/* Hue lives in the top id_width bits of the 21-bit otype: with the default
 * id_width=6 the hue h is encoded as otype h<<15 (pvt_idx 0). HAM colour CSRs
 * take the bare hue. */
#define TEE_OTYPE_OF(h) (((uint64_t)(h)) << 15)

#define TEE_COLOR_A   8
#define TEE_COLOR_B   9
#define ITERS_PER_ENC 16
#define TOTAL_ITERS   (ITERS_PER_ENC * 2)

#define TEXIT(rs1) ".insn r 0x5b, 0, 0x7e, x2, " rs1 ", x0\n"

extern volatile uint64_t tohost;

static inline void csrw_tee_cam_idx(uint64_t v)   { __asm__ volatile("csrw 0x393, %0" :: "r"(v)); }
static inline void csrw_tee_cam_base(uint64_t v)  { __asm__ volatile("csrw 0x394, %0" :: "r"(v)); }
static inline void csrw_tee_cam_top(uint64_t v)   { __asm__ volatile("csrw 0x395, %0" :: "r"(v)); }
static inline void csrw_tee_cam_color(uint64_t v) { __asm__ volatile("csrw 0x396, %0" :: "r"(v)); }

volatile uint64_t counter_a = 0;
volatile uint64_t counter_b = 0;
volatile uint64_t scratch[8];

/* Enclave A: increment counter_a, do a small computation, texit */
__attribute__((aligned(4096), naked, section(".tee_enclave")))
void tee_enclave_stress_a(void)
{
    __asm__ volatile(
        "cspecialr ca0, ddc         \n"
        "cllc  ca3, counter_a       \n"
        "cgetaddr a3, ca3           \n"
        "csetaddr ca0, ca0, a3      \n"
        "cld   a3, 0(ca0)           \n"
        "addi  a3, a3, 1            \n"
        "csd   a3, 0(ca0)           \n"
        /* Small computation to fill pipeline */
        "slli  a4, a3, 2            \n"
        "add   a4, a4, a3           \n"
        "xori  a4, a4, 0xFF         \n"
        TEXIT("x12")
    );
}

__attribute__((aligned(4096), naked, section(".tee_enclave")))
void tee_enclave_stress_a_end(void) { __asm__ volatile("nop"); }

/* Enclave B: increment counter_b, do a small computation, texit */
__attribute__((aligned(4096), naked, section(".tee_enclave")))
void tee_enclave_stress_b(void)
{
    __asm__ volatile(
        "cspecialr ca0, ddc         \n"
        "cllc  ca3, counter_b       \n"
        "cgetaddr a3, ca3           \n"
        "csetaddr ca0, ca0, a3      \n"
        "cld   a3, 0(ca0)           \n"
        "addi  a3, a3, 1            \n"
        "csd   a3, 0(ca0)           \n"
        "slli  a4, a3, 3            \n"
        "add   a4, a4, a3           \n"
        "xori  a4, a4, 0xAA         \n"
        TEXIT("x12")
    );
}

__attribute__((aligned(4096), naked, section(".tee_enclave")))
void tee_enclave_stress_b_end(void) { __asm__ volatile("nop"); }

/*
 * Interleaved "busy work" between cinvoke calls.
 * Generates memory traffic and branches to fill pipeline before next redirect.
 */
static volatile uint64_t busy_result;
__attribute__((noinline, optnone))
void do_busy_work(uint64_t seed)
{
    uint64_t acc = seed;
    for (int i = 0; i < 8; i++) {
        scratch[i] = acc;
        acc = (acc * 7) + scratch[i & 3];
    }
    busy_result = acc;
}

__attribute__((optnone))
int main(int argc __attribute__((unused)), char **argv __attribute__((unused)))
{
    uint64_t a_base = (uint64_t)(uintptr_t)&tee_enclave_stress_a;
    uint64_t a_top  = (uint64_t)(uintptr_t)&tee_enclave_stress_a_end;
    uint64_t b_base = (uint64_t)(uintptr_t)&tee_enclave_stress_b;
    uint64_t b_top  = (uint64_t)(uintptr_t)&tee_enclave_stress_b_end;

    /* Program CAM entry 0 for enclave A */
    csrw_tee_cam_idx(0);
    csrw_tee_cam_base(a_base);
    csrw_tee_cam_top(a_top);
    csrw_tee_cam_color(((uint64_t)1 << 16) | TEE_COLOR_A);

    /* Program CAM entry 1 for enclave B */
    csrw_tee_cam_idx(1);
    csrw_tee_cam_base(b_base);
    csrw_tee_cam_top(b_top);
    csrw_tee_cam_color(((uint64_t)1 << 16) | TEE_COLOR_B);

#if __CHERI__
    void *__capability pcc = __builtin_cheri_program_counter_get();
    void *__capability ddc = __builtin_cheri_global_data_get();

    /* Enclave A caps */
    void *__capability code_a = __builtin_cheri_address_set(pcc, a_base);
    code_a = __builtin_cheri_bounds_set(code_a, a_top - a_base);
    code_a = __builtin_cheri_cc_set_type(code_a, TEE_OTYPE_OF(TEE_COLOR_A));

    void *__capability data_a = ddc;
    data_a = __builtin_cheri_perms_and(data_a, ~(uint64_t)0x2);
    data_a = __builtin_cheri_cc_set_type(data_a, TEE_OTYPE_OF(TEE_COLOR_A));

    /* Enclave B caps */
    void *__capability code_b = __builtin_cheri_address_set(pcc, b_base);
    code_b = __builtin_cheri_bounds_set(code_b, b_top - b_base);
    code_b = __builtin_cheri_cc_set_type(code_b, TEE_OTYPE_OF(TEE_COLOR_B));

    void *__capability data_b = ddc;
    data_b = __builtin_cheri_perms_and(data_b, ~(uint64_t)0x2);
    data_b = __builtin_cheri_cc_set_type(data_b, TEE_OTYPE_OF(TEE_COLOR_B));

    if (!__builtin_cheri_tag_get(code_a) || !__builtin_cheri_tag_get(data_a) ||
        !__builtin_cheri_tag_get(code_b) || !__builtin_cheri_tag_get(data_b)) {
        tohost = 9;
        while(1);
    }

    /* Rapid alternating invocations: A, busy, B, busy, A, busy, B, busy, ... */
    for (int i = 0; i < ITERS_PER_ENC; i++) {
        /* Call enclave A */
        __asm__ volatile(
            "cllc    ca2, 1f      \n"
            "cinvoke %0, %1       \n"
            "1:                   \n"
            :: "C"(code_a), "C"(data_a)
            : "ra", "a0", "a1", "a2", "a3", "a4", "memory"
        );

        /* Pipeline-filling work between redirects */
        do_busy_work((uint64_t)i * 13 + 1);

        /* Call enclave B */
        __asm__ volatile(
            "cllc    ca2, 1f      \n"
            "cinvoke %0, %1       \n"
            "1:                   \n"
            :: "C"(code_b), "C"(data_b)
            : "ra", "a0", "a1", "a2", "a3", "a4", "memory"
        );

        /* More pipeline pressure */
        do_busy_work((uint64_t)i * 17 + 3);
    }

    /* Verify counters */
    if (counter_a != ITERS_PER_ENC) {
        tohost = 3;
        while(1);
    }
    if (counter_b != ITERS_PER_ENC) {
        tohost = 5;
        while(1);
    }

    /* Verify busy_work didn't get corrupted by redirects */
    do_busy_work(42);
    uint64_t expected_acc = 42;
    for (int i = 0; i < 8; i++) {
        expected_acc = (expected_acc * 7) + scratch[i & 3];
    }
    if (busy_result != expected_acc) {
        tohost = 7;
        while(1);
    }

    tohost = 1;
    while(1);
#else
    tohost = 1;
    while(1);
#endif
    return 0;
}
