/*
 * tee_cjalr_link_test.c — Test CJALR link register inside TEE enclave.
 *
 * Reproduces the bug where CJALR creates a SENTRY link cap (stripping
 * the TEE color from PCC+4). When the callee returns via cret, PCC
 * becomes unsealed → ifetch from CAM-protected memory fails (bus error).
 *
 * The enclave uses cjalr to call a subroutine, which does cret back.
 * If the link register loses the TEE color, the cret triggers a fetch
 * fault on the instruction after the cjalr.
 *
 * Build:
 *   make PORT_DIR=riscv-bare-metal GFE_TARGET=P3 CHERI=1 TOOLCHAIN=LLVM \
 *        CORE_FILES=tee_cjalr_link_test OUT=tee_cjalr_link
 *
 * tohost = 1:  PASS
 * tohost = 3:  FAIL (enclave didn't complete)
 * tohost = 5:  FAIL (wrong result)
 * tohost = 7:  FAIL (cap tag lost)
 */

#include <stdint.h>
#include <cheriintrin.h>
/* Hue lives in the top id_width bits of the 21-bit otype: with the default
 * id_width=6 the hue h is encoded as otype h<<15 (pvt_idx 0). HAM colour CSRs
 * take the bare hue. */
#define TEE_OTYPE_OF(h) (((uint64_t)(h)) << 15)

#define TEE_OTYPE 1

#define TEXIT(rs1) ".insn r 0x5b, 0, 0x7e, x2, " rs1 ", x0\n"

extern volatile uint64_t tohost;

static inline void csrw_tee_cam_idx(uint64_t v)   { __asm__ volatile("csrw 0x393, %0" :: "r"(v)); }
static inline void csrw_tee_cam_base(uint64_t v)  { __asm__ volatile("csrw 0x394, %0" :: "r"(v)); }
static inline void csrw_tee_cam_top(uint64_t v)   { __asm__ volatile("csrw 0x395, %0" :: "r"(v)); }
static inline void csrw_tee_cam_color(uint64_t v) { __asm__ volatile("csrw 0x396, %0" :: "r"(v)); }

volatile uint64_t enc_result = 0;

/*
 * Enclave subroutine: adds 42 to a1, returns via cret.
 * This is the callee — the cret here triggers the bug if cra lost color.
 */
__attribute__((aligned(4096), naked, section(".tee_enclave")))
void tee_enc_entry(void)
{
    __asm__ volatile(
        /* --- subroutine at known offset (+0x100) --- */
        /* Jump over subroutine to main enclave code */
        "j       200f                   \n"

        /* Subroutine: enc_add42 at offset +4 */
        ".p2align 2                     \n"
        "100:                           \n"
        "addi    a1, a1, 42            \n"
        "cret                           \n"

        /* Main enclave body */
        ".p2align 2                     \n"
        "200:                           \n"
        "li      a1, 0                  \n"  /* a1 = 0 */

        /* Call subroutine via cjalr (this creates link cap in cra) */
        "cllc    ca3, 100b              \n"  /* ca3 = &enc_add42 */
        "cjalr   cra, 0(ca3)            \n"  /* call — link goes in cra */

        /* If we reach here, cret worked (PCC color preserved in link) */
        /* a1 should be 42 */

        /* Call subroutine again to double-check */
        "cllc    ca3, 100b              \n"
        "cjalr   cra, 0(ca3)            \n"  /* a1 += 42 → 84 */

        /* Store result via DDC (uncolored, outside CAM region) */
        "cspecialr ca0, ddc             \n"
        "cllc    ca3, enc_result        \n"
        "cgetaddr a3, ca3               \n"
        "csetaddr ca0, ca0, a3          \n"
        "csd     a1, 0(ca0)             \n"

        /* texit: return to caller via ca2 */
        TEXIT("x12")
    );
}

__attribute__((aligned(4096), naked, section(".tee_enclave")))
void tee_enc_end(void) { __asm__ volatile("nop"); }

__attribute__((optnone))
int main(int argc __attribute__((unused)), char **argv __attribute__((unused)))
{
    uint64_t enc_base = (uint64_t)(uintptr_t)&tee_enc_entry;
    uint64_t enc_top  = (uint64_t)(uintptr_t)&tee_enc_end;

    /* Program CAM entry 0 */
    csrw_tee_cam_idx(0);
    csrw_tee_cam_base(enc_base);
    csrw_tee_cam_top(enc_top);
    csrw_tee_cam_color(((uint64_t)1 << 16) | TEE_OTYPE);

#if __CHERI__
    void *__capability pcc = __builtin_cheri_program_counter_get();
    void *__capability ddc = __builtin_cheri_global_data_get();

    /* Create sealed code cap */
    void *__capability code_cap = __builtin_cheri_address_set(pcc, enc_base);
    code_cap = __builtin_cheri_bounds_set(code_cap, enc_top - enc_base);
    code_cap = __builtin_cheri_cc_set_type(code_cap, TEE_OTYPE_OF(TEE_OTYPE));

    /* Create sealed data cap */
    void *__capability data_cap = ddc;
    data_cap = __builtin_cheri_perms_and(data_cap, ~(uint64_t)0x2);
    data_cap = __builtin_cheri_cc_set_type(data_cap, TEE_OTYPE_OF(TEE_OTYPE));

    if (!__builtin_cheri_tag_get(code_cap) || !__builtin_cheri_tag_get(data_cap)) {
        tohost = 7;
        while(1);
    }

    /* Enter enclave — cjalr inside will test link register color */
    __asm__ volatile(
        "cllc    ca2, 1f      \n"
        "cinvoke %0, %1       \n"
        "1:                   \n"
        :: "C"(code_cap), "C"(data_cap)
        : "ra", "a0", "a1", "a2", "a3", "memory"
    );

    /* Verify result: 42 + 42 = 84 */
    if (enc_result == 0) {
        tohost = 3;
        while(1);
    }
    if (enc_result != 84) {
        tohost = 5;
        while(1);
    }

    tohost = 1;  /* PASS */
    while(1);
#else
    tohost = 1;
    while(1);
#endif
    return 0;
}
