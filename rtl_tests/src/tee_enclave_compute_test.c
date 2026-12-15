/*
 * tee_enclave_compute_test.c — Enclave performs real ALU work + memory ops.
 *
 * Stresses the OOO pipeline by having the enclave execute many instructions
 * (ALU + loads/stores to its own CAM region) before texit. Exercises:
 *   - Multiple in-flight loads/stores from enclave with TEE color
 *   - OOO reordering of loads/stores within enclave
 *   - LSQ interactions with TEE-colored accesses
 *
 * The enclave computes sum(1..32) = 528 and stores it in a buffer within
 * its CAM region. After texit, main reads back via M-mode and verifies.
 *
 * Build:
 *   make PORT_DIR=riscv-bare-metal GFE_TARGET=P3 CHERI=1 TOOLCHAIN=LLVM \
 *        CORE_FILES=tee_enclave_compute_test OUT=tee_compute
 *
 * tohost = 1: PASS
 * tohost = 5: FAIL (wrong result)
 * tohost = 7: FAIL (enclave didn't reach completion)
 */

#include <stdint.h>
#include <cheriintrin.h>
/* Hue lives in the top id_width bits of the 21-bit otype: with the default
 * id_width=6 the hue h is encoded as otype h<<15 (pvt_idx 0). HAM colour CSRs
 * take the bare hue. */
#define TEE_OTYPE_OF(h) (((uint64_t)(h)) << 15)

#define TEE_OTYPE 7

#define TEXIT(rs1) ".insn r 0x5b, 0, 0x7e, x2, " rs1 ", x0\n"

extern volatile uint64_t tohost;

static inline void csrw_tee_cam_idx(uint64_t v)   { __asm__ volatile("csrw 0x393, %0" :: "r"(v)); }
static inline void csrw_tee_cam_base(uint64_t v)  { __asm__ volatile("csrw 0x394, %0" :: "r"(v)); }
static inline void csrw_tee_cam_top(uint64_t v)   { __asm__ volatile("csrw 0x395, %0" :: "r"(v)); }
static inline void csrw_tee_cam_color(uint64_t v) { __asm__ volatile("csrw 0x396, %0" :: "r"(v)); }

/*
 * Enclave code: compute sum(1..32) by store-accumulate in data area.
 * CAM covers 8KB: code at base (4K), data at base+4096 (4K).
 * Uses c31 (TEE-colored data cap) for all memory access.
 */
__attribute__((aligned(8192), naked, section(".tee_enclave")))
void tee_enclave_compute(void)
{
    __asm__ volatile(
        /* ca0 = TEE-colored cap pointing to data area (base + 4096) */
        "cllc  ca3, tee_enclave_compute \n"
        "cgetaddr a4, ca3           \n"
        "li    a3, 4096             \n"
        "add   a4, a4, a3           \n"  /* a4 = data area address */
        "csetaddr ca0, c31, a4      \n"  /* ca0 = TEE-colored ptr to data */
        /* Initialize data[0] = 0 (accumulator) */
        "li    a1, 0                \n"
        "csd   a1, 0(ca0)           \n"
        /* Loop: add i to accumulator for i = 1..32 */
        "li    a1, 1                \n"  /* i = 1 */
        "li    a6, 33               \n"  /* limit */
        "100:                       \n"
        "cld   a3, 0(ca0)           \n"  /* load accumulator */
        "add   a3, a3, a1           \n"  /* acc += i */
        "csd   a3, 0(ca0)           \n"  /* store back */
        "addi  a1, a1, 1            \n"  /* i++ */
        "blt   a1, a6, 100b        \n"  /* loop */
        /* Store completion marker at data[1] */
        "li    a3, 0xCAFE           \n"
        "csd   a3, 8(ca0)           \n"
        TEXIT("x12")
    );
}

__attribute__((aligned(4096), naked, section(".tee_enclave")))
void tee_enclave_compute_end(void) { __asm__ volatile("nop"); }

__attribute__((optnone))
int main(int argc __attribute__((unused)), char **argv __attribute__((unused)))
{
    uint64_t enclave_base = (uint64_t)(uintptr_t)&tee_enclave_compute;
    /* 2 pages: code (4K) + data (4K) = 8K total */
    uint64_t enclave_top  = enclave_base + 8192;

    csrw_tee_cam_idx(0);
    csrw_tee_cam_base(enclave_base);
    csrw_tee_cam_top(enclave_top);
    csrw_tee_cam_color(((uint64_t)1 << 16) | TEE_OTYPE);

#if __CHERI__
    void *__capability pcc = __builtin_cheri_program_counter_get();
    void *__capability code_cap = __builtin_cheri_address_set(pcc, enclave_base);
    code_cap = __builtin_cheri_bounds_set(code_cap, 8192);
    code_cap = __builtin_cheri_cc_set_type(code_cap, TEE_OTYPE_OF(TEE_OTYPE));

    void *__capability ddc = __builtin_cheri_global_data_get();
    void *__capability data_cap = __builtin_cheri_address_set(ddc, enclave_base);
    data_cap = __builtin_cheri_bounds_set(data_cap, 8192);
    data_cap = __builtin_cheri_perms_and(data_cap, ~(uint64_t)0x2);
    data_cap = __builtin_cheri_cc_set_type(data_cap, TEE_OTYPE_OF(TEE_OTYPE));

    __asm__ volatile(
        "cllc    ca2, 1f      \n"
        "cinvoke %0, %1       \n"
        "1:                   \n"
        :: "C"(code_cap), "C"(data_cap)
        : "ra", "a0", "a1", "a2", "a3", "a4", "memory"
    );

    /* Read data area: enclave wrote at offset 4096 from base */
    /* purecap: derive the pointer from DDC; an integer cast yields an untagged capability */
    volatile uint64_t *data_area = (volatile uint64_t *)__builtin_cheri_address_set(
        __builtin_cheri_global_data_get(), enclave_base + 4096);

    if (data_area[1] != 0xCAFE) {
        tohost = 7;  /* enclave didn't complete */
        while(1);
    }

    /* sum(1..32) = 32*33/2 = 528 */
    if (data_area[0] != 528) {
        tohost = 5;  /* wrong computation */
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
