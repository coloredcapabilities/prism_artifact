/*
 * tee_ocall_loop_test.c — Simulate OCALL pattern: cinvoke/texit many times.
 *
 * Mimics the real OCALL loop from sgx-kmeans: host cinvokes, enclave does
 * work, texit (OCALL), host does something, re-cinvokes (OCALL resume).
 * This is the exact pattern that hangs the kmeans demo.
 *
 * Does 20 "OCALL" round-trips with varying amounts of work in the enclave
 * and host between each cinvoke/texit pair.
 *
 * Build:
 *   make PORT_DIR=riscv-bare-metal GFE_TARGET=P3 CHERI=1 TOOLCHAIN=LLVM \
 *        CORE_FILES=tee_ocall_loop_test OUT=tee_ocall_loop
 *
 * tohost = 1: PASS
 * tohost = 3: FAIL (enclave counter wrong)
 * tohost = 5: FAIL (host counter wrong)
 * tohost = 9: FAIL (cap creation failed)
 */

#include <stdint.h>
#include <cheriintrin.h>
/* Hue lives in the top id_width bits of the 21-bit otype: with the default
 * id_width=6 the hue h is encoded as otype h<<15 (pvt_idx 0). HAM colour CSRs
 * take the bare hue. */
#define TEE_OTYPE_OF(h) (((uint64_t)(h)) << 15)

#define TEE_OTYPE     1
#define NUM_ROUNDS   20

#define TEXIT(rs1) ".insn r 0x5b, 0, 0x7e, x2, " rs1 ", x0\n"

extern volatile uint64_t tohost;

static inline void csrw_tee_cam_idx(uint64_t v)   { __asm__ volatile("csrw 0x393, %0" :: "r"(v)); }
static inline void csrw_tee_cam_base(uint64_t v)  { __asm__ volatile("csrw 0x394, %0" :: "r"(v)); }
static inline void csrw_tee_cam_top(uint64_t v)   { __asm__ volatile("csrw 0x395, %0" :: "r"(v)); }
static inline void csrw_tee_cam_color(uint64_t v) { __asm__ volatile("csrw 0x396, %0" :: "r"(v)); }

volatile uint64_t enc_counter = 0;
volatile uint64_t host_counter = 0;
volatile uint64_t scratch_buf[16];

/*
 * Enclave: does varying amount of work (based on enc_counter), then texit.
 * Uses DDC to access shared counter (M-mode bypass allows this).
 */
__attribute__((aligned(4096), naked, section(".tee_enclave")))
void tee_enclave_ocall(void)
{
    __asm__ volatile(
        "cspecialr ca0, ddc         \n"

        /* Load and increment enc_counter */
        "cllc  ca3, enc_counter     \n"
        "cgetaddr a3, ca3           \n"
        "csetaddr ca4, ca0, a3      \n"
        "cld   a1, 0(ca4)           \n"
        "addi  a1, a1, 1            \n"
        "csd   a1, 0(ca4)           \n"

        /* Variable-length work: loop (enc_counter * 4) times */
        "slli  a6, a1, 2            \n"  /* a6 = counter * 4 */
        "li    a3, 0                \n"
        "100:                       \n"
        "bge   a3, a6, 200f         \n"
        "addi  a3, a3, 1            \n"
        "xori  a4, a3, 0x55         \n"
        "add   a4, a4, a3           \n"
        "j     100b                 \n"
        "200:                       \n"

        /* Store work result in scratch_buf[0] */
        "cllc  ca3, scratch_buf     \n"
        "cgetaddr a3, ca3           \n"
        "csetaddr ca4, ca0, a3      \n"
        "csd   a4, 0(ca4)           \n"

        TEXIT("x12")
    );
}

__attribute__((aligned(4096), naked, section(".tee_enclave")))
void tee_enclave_ocall_end(void) { __asm__ volatile("nop"); }

/*
 * Host-side "OCALL work": variable-length computation between re-entry.
 * Simulates printf or other host work.
 */
__attribute__((noinline, optnone))
void host_ocall_work(uint64_t round)
{
    host_counter++;
    /* Variable work: more stores as round increases */
    for (uint64_t i = 0; i < (round & 7) + 1; i++) {
        scratch_buf[i & 15] = round * 7 + i;
    }
}

__attribute__((optnone))
int main(int argc __attribute__((unused)), char **argv __attribute__((unused)))
{
    uint64_t enclave_base = (uint64_t)(uintptr_t)&tee_enclave_ocall;
    uint64_t enclave_top  = (uint64_t)(uintptr_t)&tee_enclave_ocall_end;

    csrw_tee_cam_idx(0);
    csrw_tee_cam_base(enclave_base);
    csrw_tee_cam_top(enclave_top);
    csrw_tee_cam_color(((uint64_t)1 << 16) | TEE_OTYPE);

#if __CHERI__
    void *__capability pcc = __builtin_cheri_program_counter_get();
    void *__capability code_cap = __builtin_cheri_address_set(pcc, enclave_base);
    code_cap = __builtin_cheri_bounds_set(code_cap, enclave_top - enclave_base);
    code_cap = __builtin_cheri_cc_set_type(code_cap, TEE_OTYPE_OF(TEE_OTYPE));

    void *__capability ddc = __builtin_cheri_global_data_get();
    void *__capability data_cap = ddc;
    data_cap = __builtin_cheri_perms_and(data_cap, ~(uint64_t)0x2);
    data_cap = __builtin_cheri_cc_set_type(data_cap, TEE_OTYPE_OF(TEE_OTYPE));

    if (!__builtin_cheri_tag_get(code_cap) || !__builtin_cheri_tag_get(data_cap)) {
        tohost = 9;
        while(1);
    }

    /* OCALL loop: cinvoke → enclave work → texit → host work → repeat */
    for (uint64_t round = 0; round < NUM_ROUNDS; round++) {
        __asm__ volatile(
            "cllc    ca2, 1f      \n"
            "cinvoke %0, %1       \n"
            "1:                   \n"
            :: "C"(code_cap), "C"(data_cap)
            : "ra", "a0", "a1", "a2", "a3", "a4", "memory"
        );

        /* Simulate host OCALL dispatch work */
        host_ocall_work(round);
    }

    if (enc_counter != NUM_ROUNDS) {
        tohost = 3;
        while(1);
    }
    if (host_counter != NUM_ROUNDS) {
        tohost = 5;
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
