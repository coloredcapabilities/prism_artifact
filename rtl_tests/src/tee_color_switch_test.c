/*
 * tee_color_switch_test.c — Rapid color switching between 4 enclaves.
 *
 * Stresses CAM activate/deactivate with many different colors in sequence.
 * Tests that the CAM correctly tracks which entries are active/inactive
 * as enclaves are entered and exited in round-robin fashion.
 *
 * Sequence: A→B→C→D→A→B→C→D (each enclave increments its own counter)
 *
 * Build:
 *   make PORT_DIR=riscv-bare-metal GFE_TARGET=P3 CHERI=1 TOOLCHAIN=LLVM \
 *        CORE_FILES=tee_color_switch_test OUT=tee_color_switch
 *
 * tohost = 1: PASS (all 4 enclaves ran twice each)
 * tohost = 5: FAIL (counter mismatch)
 * tohost = 7: FAIL (cap creation failed)
 */

#include <stdint.h>
#include <cheriintrin.h>
/* Hue lives in the top id_width bits of the 21-bit otype: with the default
 * id_width=6 the hue h is encoded as otype h<<15 (pvt_idx 0). HAM colour CSRs
 * take the bare hue. */
#define TEE_OTYPE_OF(h) (((uint64_t)(h)) << 15)

#define NUM_ENCLAVES  4
#define NUM_ROUNDS    2
#define TEE_COLOR_BASE 10  /* colors 10, 11, 12, 13 */

#define TEXIT(rs1) ".insn r 0x5b, 0, 0x7e, x2, " rs1 ", x0\n"

extern volatile uint64_t tohost;

static inline void csrw_tee_cam_idx(uint64_t v)   { __asm__ volatile("csrw 0x393, %0" :: "r"(v)); }
static inline void csrw_tee_cam_base(uint64_t v)  { __asm__ volatile("csrw 0x394, %0" :: "r"(v)); }
static inline void csrw_tee_cam_top(uint64_t v)   { __asm__ volatile("csrw 0x395, %0" :: "r"(v)); }
static inline void csrw_tee_cam_color(uint64_t v) { __asm__ volatile("csrw 0x396, %0" :: "r"(v)); }

volatile uint64_t counter_a = 0;
volatile uint64_t counter_b = 0;
volatile uint64_t counter_c = 0;
volatile uint64_t counter_d = 0;

#define MAKE_ENCLAVE(name, counter_sym)                     \
__attribute__((aligned(4096), naked, section(".tee_enclave")))     \
void name(void)                                            \
{                                                          \
    __asm__ volatile(                                      \
        "cspecialr ca0, ddc         \n"                    \
        "cllc  ca3, " #counter_sym "\n"                   \
        "cgetaddr a3, ca3           \n"                    \
        "csetaddr ca0, ca0, a3      \n"                    \
        "cld   a3, 0(ca0)           \n"                    \
        "addi  a3, a3, 1            \n"                    \
        "csd   a3, 0(ca0)           \n"                    \
        TEXIT("x12")                                       \
    );                                                     \
}                                                          \
__attribute__((aligned(4096), naked, section(".tee_enclave")))     \
void name##_end(void) { __asm__ volatile("nop"); }

MAKE_ENCLAVE(tee_enc_a, counter_a)
MAKE_ENCLAVE(tee_enc_b, counter_b)
MAKE_ENCLAVE(tee_enc_c, counter_c)
MAKE_ENCLAVE(tee_enc_d, counter_d)

__attribute__((optnone))
int main(int argc __attribute__((unused)), char **argv __attribute__((unused)))
{
    struct {
        uint64_t base;
        uint64_t top;
    } regions[NUM_ENCLAVES] = {
        { (uint64_t)(uintptr_t)&tee_enc_a, (uint64_t)(uintptr_t)&tee_enc_a_end },
        { (uint64_t)(uintptr_t)&tee_enc_b, (uint64_t)(uintptr_t)&tee_enc_b_end },
        { (uint64_t)(uintptr_t)&tee_enc_c, (uint64_t)(uintptr_t)&tee_enc_c_end },
        { (uint64_t)(uintptr_t)&tee_enc_d, (uint64_t)(uintptr_t)&tee_enc_d_end },
    };

    /* Program 4 CAM entries */
    for (int i = 0; i < NUM_ENCLAVES; i++) {
        csrw_tee_cam_idx(i);
        csrw_tee_cam_base(regions[i].base);
        csrw_tee_cam_top(regions[i].top);
        csrw_tee_cam_color(((uint64_t)1 << 16) | (TEE_COLOR_BASE + i));
    }

#if __CHERI__
    void *__capability pcc = __builtin_cheri_program_counter_get();
    void *__capability ddc = __builtin_cheri_global_data_get();

    struct {
        void *__capability code;
        void *__capability data;
    } caps[NUM_ENCLAVES];

    for (int i = 0; i < NUM_ENCLAVES; i++) {
        void *__capability code = __builtin_cheri_address_set(pcc, regions[i].base);
        code = __builtin_cheri_bounds_set(code, regions[i].top - regions[i].base);
        code = __builtin_cheri_cc_set_type(code, TEE_OTYPE_OF(TEE_COLOR_BASE + i));

        void *__capability data = ddc;
        data = __builtin_cheri_perms_and(data, ~(uint64_t)0x2);
        data = __builtin_cheri_cc_set_type(data, TEE_OTYPE_OF(TEE_COLOR_BASE + i));

        if (!__builtin_cheri_tag_get(code) || !__builtin_cheri_tag_get(data)) {
            tohost = 7;
            while(1);
        }
        caps[i].code = code;
        caps[i].data = data;
    }

    /* Round-robin: A→B→C→D repeated NUM_ROUNDS times */
    for (int r = 0; r < NUM_ROUNDS; r++) {
        for (int i = 0; i < NUM_ENCLAVES; i++) {
            __asm__ volatile(
                "cllc    ca2, 1f      \n"
                "cinvoke %0, %1       \n"
                "1:                   \n"
                :: "C"(caps[i].code), "C"(caps[i].data)
                : "ra", "a0", "a1", "a2", "a3", "memory"
            );
        }
    }

    /* Verify all counters = NUM_ROUNDS */
    if (counter_a != NUM_ROUNDS || counter_b != NUM_ROUNDS ||
        counter_c != NUM_ROUNDS || counter_d != NUM_ROUNDS) {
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
