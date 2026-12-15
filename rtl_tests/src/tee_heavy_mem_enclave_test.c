/*
 * tee_heavy_mem_enclave_test.c — Enclave performs intensive memory operations.
 *
 * Stresses the ObjId-skip path for TEE colors (1-64). The enclave does many
 * loads and stores through a TEE-colored capability (c31/DDC) to exercise:
 *   - The `color > 64` guard in MemExePipeline that skips ObjId table lookup
 *   - Multiple in-flight memory ops in the OOO pipeline with TEE color
 *   - Back-to-back loads/stores from different offsets (cache line crossings)
 *   - Store-to-load forwarding within enclave context
 *
 * The enclave fills a 256-byte buffer with sequential values, then sums them.
 * Main verifies the sum after texit.
 *
 * Build:
 *   make PORT_DIR=riscv-bare-metal GFE_TARGET=P3 CHERI=1 TOOLCHAIN=LLVM \
 *        CORE_FILES=tee_heavy_mem_enclave_test OUT=tee_heavy_mem
 *
 * tohost = 1: PASS
 * tohost = 3: FAIL (buffer fill verification failed)
 * tohost = 5: FAIL (sum mismatch)
 * tohost = 7: FAIL (enclave didn't complete)
 * tohost = 9: FAIL (cap creation failed)
 */

#include <stdint.h>
#include <cheriintrin.h>
/* Hue lives in the top id_width bits of the 21-bit otype: with the default
 * id_width=6 the hue h is encoded as otype h<<15 (pvt_idx 0). HAM colour CSRs
 * take the bare hue. */
#define TEE_OTYPE_OF(h) (((uint64_t)(h)) << 15)

#define TEE_OTYPE 2

#define TEXIT(rs1) ".insn r 0x5b, 0, 0x7e, x2, " rs1 ", x0\n"

extern volatile uint64_t tohost;

static inline void csrw_tee_cam_idx(uint64_t v)   { __asm__ volatile("csrw 0x393, %0" :: "r"(v)); }
static inline void csrw_tee_cam_base(uint64_t v)  { __asm__ volatile("csrw 0x394, %0" :: "r"(v)); }
static inline void csrw_tee_cam_top(uint64_t v)   { __asm__ volatile("csrw 0x395, %0" :: "r"(v)); }
static inline void csrw_tee_cam_color(uint64_t v) { __asm__ volatile("csrw 0x396, %0" :: "r"(v)); }

/*
 * Enclave region: 16KB
 *   - 4K code
 *   - 4K data (working buffer — 32 uint64_t slots = 256 bytes used)
 *   - 4K result area (sum + completion marker)
 *   - 4K padding
 */
__attribute__((aligned(16384), naked, section(".tee_enclave")))
void tee_enclave_heavy(void)
{
    __asm__ volatile(
        /* ca0 = TEE-colored ptr to data area (base + 4096) */
        "cllc  ca3, tee_enclave_heavy   \n"
        "cgetaddr a4, ca3               \n"
        "li    a3, 4096                 \n"
        "add   a4, a4, a3              \n"  /* a4 = data area */
        "csetaddr ca0, c31, a4          \n"  /* ca0 = colored data ptr */

        /* ca1 = TEE-colored ptr to result area (base + 8192) */
        "cllc  ca3, tee_enclave_heavy   \n"
        "cgetaddr a5, ca3               \n"
        "li    a3, 8192                 \n"  /* after cllc: cllc ca3 clobbers a3 */
        "add   a5, a5, a3              \n"
        "csetaddr ct2, c31, a5          \n"  /* ct2 = colored result ptr (ca1 aliases the a1 loop counter) */

        /* Phase 1: Fill buffer[0..31] with sequential values (i*3+1) */
        "li    a1, 0                    \n"  /* i = 0 */
        "li    t1, 32                   \n"  /* limit */
        "100:                           \n"
        "slli  a3, a1, 1               \n"  /* a3 = i*2 */
        "add   a3, a3, a1              \n"  /* a3 = i*3 */
        "addi  a3, a3, 1               \n"  /* a3 = i*3 + 1 */
        "slli  a5, a1, 3               \n"  /* offset = i*8 */
        "add   a5, a5, a4              \n"  /* addr = data_area + offset */
        "csetaddr ca6, c31, a5          \n"
        "csd   a3, 0(ca6)              \n"  /* store via colored cap */
        "addi  a1, a1, 1               \n"
        "blt   a1, t1, 100b            \n"

        /* Phase 2: Read them all back and sum (exercises store-to-load fwd) */
        "li    a1, 0                    \n"  /* i = 0 */
        "li    a6, 0                    \n"  /* sum = 0 */
        "200:                           \n"
        "slli  a5, a1, 3               \n"
        "add   a5, a5, a4              \n"
        "csetaddr ca7, c31, a5          \n"
        "cld   a3, 0(ca7)              \n"  /* load via colored cap */
        "add   a6, a6, a3              \n"  /* sum += buffer[i] */
        "addi  a1, a1, 1               \n"
        "blt   a1, t1, 200b            \n"

        /* Phase 3: Interleaved load-store pattern (stress OOO reorder) */
        "li    a1, 0                    \n"
        "li    t1, 16                   \n"
        "300:                           \n"
        "slli  a5, a1, 3               \n"
        "add   a5, a5, a4              \n"
        "csetaddr ca7, c31, a5          \n"
        "cld   a3, 0(ca7)              \n"  /* load buffer[i] */
        "addi  a3, a3, 100             \n"  /* modify */
        "csd   a3, 0(ca7)              \n"  /* store back buffer[i] */
        "addi  a5, a5, 128             \n"  /* buffer[i+16] */
        "csetaddr ca7, c31, a5          \n"
        "cld   a3, 0(ca7)              \n"  /* load buffer[i+16] */
        "addi  a3, a3, 200             \n"
        "csd   a3, 0(ca7)              \n"  /* store back buffer[i+16] */
        "addi  a1, a1, 1               \n"
        "blt   a1, t1, 300b            \n"

        /* Store sum in result area */
        "csd   a6, 0(ct2)              \n"
        /* Store completion marker */
        "li    a3, 0xBEEF              \n"
        "csd   a3, 8(ct2)              \n"
        TEXIT("x12")
    );
}

__attribute__((aligned(4096), naked, section(".tee_enclave")))
void tee_enclave_heavy_end(void) { __asm__ volatile("nop"); }

__attribute__((optnone))
int main(int argc __attribute__((unused)), char **argv __attribute__((unused)))
{
    uint64_t enclave_base = (uint64_t)(uintptr_t)&tee_enclave_heavy;
    uint64_t enclave_top  = enclave_base + 16384;

    csrw_tee_cam_idx(0);
    csrw_tee_cam_base(enclave_base);
    csrw_tee_cam_top(enclave_top);
    csrw_tee_cam_color(((uint64_t)1 << 16) | TEE_OTYPE);

#if __CHERI__
    void *__capability pcc = __builtin_cheri_program_counter_get();
    void *__capability code_cap = __builtin_cheri_address_set(pcc, enclave_base);
    code_cap = __builtin_cheri_bounds_set(code_cap, 16384);
    code_cap = __builtin_cheri_cc_set_type(code_cap, TEE_OTYPE_OF(TEE_OTYPE));

    void *__capability ddc = __builtin_cheri_global_data_get();
    void *__capability data_cap = __builtin_cheri_address_set(ddc, enclave_base);
    data_cap = __builtin_cheri_bounds_set(data_cap, 16384);
    data_cap = __builtin_cheri_perms_and(data_cap, ~(uint64_t)0x2);
    data_cap = __builtin_cheri_cc_set_type(data_cap, TEE_OTYPE_OF(TEE_OTYPE));

    if (!__builtin_cheri_tag_get(code_cap) || !__builtin_cheri_tag_get(data_cap)) {
        tohost = 9;
        while(1);
    }

    __asm__ volatile(
        "cllc    ca2, 1f      \n"
        "cinvoke %0, %1       \n"
        "1:                   \n"
        :: "C"(code_cap), "C"(data_cap)
        : "ra", "a0", "a1", "a2", "a3", "a4", "a5", "a6", "a7", "memory"
    );

    /* Verify results (M-mode reads TEE area — exercises M-mode bypass on valid CAM) */
    volatile uint64_t *result_area = (volatile uint64_t *)__builtin_cheri_address_set(__builtin_cheri_global_data_get(), enclave_base + 8192);

    if (result_area[1] != 0xBEEF) {
        tohost = 7;
        while(1);
    }

    /* Expected sum: sum(i*3+1 for i=0..31) = sum(1,4,7,...,94) = 32*1 + 3*sum(0..31) = 32 + 3*496 = 1520 */
    if (result_area[0] != 1520) {
        tohost = 5;
        while(1);
    }

    /* Spot-check buffer values after phase 3:
     * buffer[0] was 1, after +100 = 101
     * buffer[16] was 49, after +200 = 249 */
    volatile uint64_t *data_area = (volatile uint64_t *)__builtin_cheri_address_set(__builtin_cheri_global_data_get(), enclave_base + 4096);
    if (data_area[0] != 101) {
        tohost = 3;
        while(1);
    }
    if (data_area[16] != 249) {
        tohost = 3;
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
