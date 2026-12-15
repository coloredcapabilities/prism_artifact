/*
 * tee_ham_active_cost_test.c — Cycle cost of the HAM check while a hue is active.
 *
 * MiBench (artifact E6) shows the HAM costs no cycles when no hue is active.
 * This test measures the other case: the same load/add/store loop over a 2 KB
 * buffer, run (a) in U-mode as the host, through a hue-less capability, and
 * (b) inside an enclave (U-mode, hue 1 active) through the hue data capability
 * on an in-region page, so that every fetch and every data access is checked
 * against a valid HAM entry. Both are timed with the U-mode cycle counter.
 *   M-mode:  program HAM entry 0 (hue 1) over the 8 KB enclave region (code page +
 *            data page), mcounteren.CY = 1, mret into a U-mode stub.
 *   U-mode:  one untimed warm-up pass of both loops (caches, HAM), then
 *            t = rdcycle; cjalr loop_host (host buffer); t' = rdcycle;
 *            cinvoke enclave (loop over the in-region page, texit); t'' = rdcycle.
 * Result word in tohost: [63:32] cycles in the enclave (incl. one cinvoke+texit),
 * [31:8] cycles for the host loop (incl. one cjalr+cret), [7:0] = 1.
 * run_tee_rtl_tests.sh decodes it. The loop is 32 x 256 load+store pairs.
 *
 * Build:
 *   make PORT_DIR=riscv-bare-metal GFE_TARGET=P3 CHERI=1 TOOLCHAIN=LLVM \
 *        CORE_FILES=tee_ham_active_cost_test OUT=tee_ham_active_cost
 *
 * Variant HOST_COLORED (tee_ham_active_cost_cc_test.c): no HAM, no enclave; times
 * the host loop through a plain capability ([31:8]) and through a PICASSO-coloured
 * capability (otype 0x100: tee_id 0, application colour; [63:32]). Separates the
 * cost of the coloured-capability load/store path inherited from PICASSO from
 * PRISM's HAM; runs on the PICASSO core as well.
 *
 * tohost low byte = 1: PASS (cycle counts in the upper bits)
 * tohost = 7: FAIL (capability tag lost)
 * tohost = mepc<<32 | mtval<<16 | 0x100 | mcause: an unexpected trap (debug aid)
 */
#include <stdint.h>
#include <cheriintrin.h>
#define TEE_OTYPE_OF(h) (((uint64_t)(h)) << 15)
#define TEE_HUE 1
#define TEXIT(rs1) ".insn r 0x5b, 0, 0x7e, x2, " rs1 ", x0\n"
extern volatile uint64_t tohost;
#ifdef HOST_ALIGNED
volatile uint64_t host_buf[512] __attribute__((aligned(4096)));  /* control: page-aligned like the enclave buffer */
#else
volatile uint64_t host_buf[512] __attribute__((aligned(64)));   /* 2 KB used; 4 KB for LS_SPLIT */
#endif
#ifndef ENCL_OFFSET
#define ENCL_OFFSET 4096                                          /* enclave buffer = region base + ENCL_OFFSET */
#endif

static inline void csrw_tee_cam_idx(uint64_t v)   { __asm__ volatile("csrw 0x393, %0" :: "r"(v)); }
static inline void csrw_tee_cam_base(uint64_t v)  { __asm__ volatile("csrw 0x394, %0" :: "r"(v)); }
static inline void csrw_tee_cam_top(uint64_t v)   { __asm__ volatile("csrw 0x395, %0" :: "r"(v)); }
static inline void csrw_tee_cam_color(uint64_t v) { __asm__ volatile("csrw 0x396, %0" :: "r"(v)); }

/* The timed loop. ca3 = buffer (256 x 8 bytes). Uses t0-t2, a5, a7, ca6 only
 * (ca2 is the texit return sentry inside the enclave). */
/* LOAD_ONLY / STORE_ONLY (tee_ham_active_cost_{ld,st}_test.c) select the access mix. */
#if defined(LOAD_ONLY)
#define LOOP_ACCESS "cld   a7, 0(ca6)             \n" "add   a5, a5, a7             \n"
#elif defined(LS_SPLIT)
/* ca6 runs over buf[256..511]; load from there, store 2 KB lower (a different cache line) */
#define LOOP_PTR_INIT "cincoffset ca6, ca3, 2047     \n" "cincoffset ca6, ca6, 1        \n"
#define LOOP_ACCESS "cld   a7, 0(ca6)             \n" "add   a5, a5, a7             \n" "csd   a5, -2048(ca6)         \n"
#elif defined(STORE_ONLY)
#define LOOP_ACCESS "addi  a5, a5, 1              \n" "csd   a5, 0(ca6)             \n"
#else
#define LOOP_ACCESS "cld   a7, 0(ca6)             \n" "add   a5, a5, a7             \n" "csd   a5, 0(ca6)             \n"
#endif
#ifndef LOOP_PTR_INIT
#define LOOP_PTR_INIT "cmove ca6, ca3               \n"
#endif
#define LOOP_BODY \
        "li    t0, 32                 \n" \
        "1:                           \n" \
        LOOP_PTR_INIT \
        "li    t1, 0                  \n" \
        "li    t2, 256                \n" \
        "li    a5, 0                  \n" \
        "2:                           \n" \
        LOOP_ACCESS \
        "cincoffset ca6, ca6, 8       \n" \
        "addi  t1, t1, 1              \n" \
        "blt   t1, t2, 2b             \n" \
        "addi  t0, t0, -1             \n" \
        "bnez  t0, 1b                 \n"

/* M-mode trap handler: any trap is unexpected -> tohost = 0x100 | mcause. */
__attribute__((naked, aligned(4)))
void trap_handler(void)
{
    __asm__ volatile(
        ".option norvc                \n"
        "csrr  t1, mcause             \n"
        "cspecialr ct3, ddc           \n"
        "cllc  ct4, tohost            \n"
        "cgetaddr t0, ct4             \n"
        "csetaddr ct4, ct3, t0        \n"
        "ori   t1, t1, 0x100          \n"
        "csrr  t2, mtval              \n"      /* cap cause/reg for mcause 0x1c */
        "slli  t2, t2, 16             \n"
        "or    t1, t1, t2             \n"
        "csrr  t2, mepc               \n"
        "slli  t2, t2, 32             \n"
        "or    t1, t1, t2             \n"
        "csd   t1, 0(ct4)             \n"
        "5:    j 5b                   \n"
    );
}

/* Host copy of the loop (U-mode, no hue). */
__attribute__((naked, aligned(16)))
void loop_host(void)
{
    __asm__ volatile(
        ".option norvc                \n"
        LOOP_BODY
        "cret                         \n"
    );
}

/* U-mode stub: time the host loop, then the enclave, then report. */
__attribute__((naked, aligned(16)))
void umode_stub(void)
{
#ifdef HOST_COLORED
    /* ca0 = plain cap to host_buf, ca1 = PICASSO-coloured cap to host_buf. */
    __asm__ volatile(
        ".option norvc                \n"
        "cmove ca3, ca0               \n"
        "cllc  ca4, loop_host         \n"
        "cjalr ca4                    \n"      /* warm-up, plain */
        "cmove ca3, ca1               \n"
        "cllc  ca4, loop_host         \n"
        "cjalr ca4                    \n"      /* warm-up, coloured */
        "cmove ca3, ca0               \n"
        "rdcycle t3                   \n"
        "cllc  ca4, loop_host         \n"
        "cjalr ca4                    \n"
        "rdcycle t4                   \n"
        "cmove ca3, ca1               \n"
        "cllc  ca4, loop_host         \n"
        "cjalr ca4                    \n"
        "rdcycle t5                   \n"
        "sub   t5, t5, t4             \n"
        "sub   t4, t4, t3             \n"
        "slli  t5, t5, 32             \n"
        "slli  t4, t4, 40             \n"
        "srli  t4, t4, 32             \n"
        "or    t5, t5, t4             \n"
        "ori   t5, t5, 1              \n"
        "cspecialr ca3, ddc           \n"
        "cllc  ca4, tohost            \n"
        "cgetaddr a4, ca4             \n"
        "csetaddr ca3, ca3, a4        \n"
        "csd   t5, 0(ca3)             \n"
        "2:    j 2b                   \n"
    );
#else
    __asm__ volatile(
        ".option norvc                \n"
        /* ca3 = DDC-derived pointer to host_buf */
        "cspecialr ca3, ddc           \n"
        "cllc  ca4, host_buf          \n"
        "cgetaddr a4, ca4             \n"
        "csetaddr ca3, ca3, a4        \n"
        /* warm-up pass of both (cold caches would otherwise be charged to whichever runs first) */
        "cllc  ca4, loop_host         \n"
        "cjalr ca4                    \n"
        "cllc  ca2, 0f                \n"
        "cinvoke ca0, ca1             \n"
        "0:                           \n"
        /* timed pass */
        "cspecialr ca3, ddc           \n"
        "cllc  ca4, host_buf          \n"
        "cgetaddr a4, ca4             \n"
        "csetaddr ca3, ca3, a4        \n"
        "rdcycle t3                   \n"
        "cllc  ca4, loop_host         \n"
        "cjalr ca4                    \n"
        "rdcycle t4                   \n"
        "cllc  ca2, 1f                \n"
        "cinvoke ca0, ca1             \n"
        "1:                           \n"
        "rdcycle t5                   \n"
        /* result = (encl << 32) | ((host & 0xffffff) << 8) | 1 */
        "sub   t5, t5, t4             \n"
        "sub   t4, t4, t3             \n"
        "slli  t5, t5, 32             \n"
        "slli  t4, t4, 40             \n"
        "srli  t4, t4, 32             \n"
        "or    t5, t5, t4             \n"
        "ori   t5, t5, 1              \n"
        "cspecialr ca3, ddc           \n"
        "cllc  ca4, tohost            \n"
        "cgetaddr a4, ca4             \n"
        "csetaddr ca3, ca3, a4        \n"
        "csd   t5, 0(ca3)             \n"
        "2:    j 2b                   \n"
    );
#endif
}

/* Enclave (hue 1): the same loop over the in-region data page (base + 4096). */
__attribute__((aligned(8192), naked, section(".tee_enclave")))
void tee_enclave_code(void)
{
    __asm__ volatile(
        ".option norvc                \n"
        "cllc  ca3, tee_enclave_code  \n"
        "cgetaddr a3, ca3             \n"
        "li    a4, %0                 \n"
        "add   a3, a3, a4             \n"
        "csetaddr ca3, c31, a3        \n"      /* c31 = hue data cap */
        LOOP_BODY
        TEXIT("x12")
        "nop                          \n"
        :: "i"(ENCL_OFFSET)
    );
}
/* End symbol placed at base + 8192, i.e. just past the region, so that the data
 * page [base+4096, base+8192) contains no code: a line that holds fetched code
 * and is then written costs a pipeline flush per store (~250 cycles on Toooba). */
__attribute__((aligned(8192), naked, section(".tee_enclave")))
void tee_enclave_end(void) { __asm__ volatile("nop"); }

__attribute__((optnone))
int main(int argc __attribute__((unused)), char **argv __attribute__((unused)))
{
    __asm__ volatile(
        "cllc      ct0, trap_handler  \n"
        "li        t1, 1              \n"
        "csetflags ct0, ct0, t1       \n"
        "cspecialw mtcc, ct0          \n"
        "li        t1, 7              \n"
        "csrw      mcounteren, t1     \n" ::: "t0", "t1");   /* U-mode rdcycle */

#ifdef HOST_COLORED
    /* No HAM entry, no enclave: ca0 = plain cap, ca1 = PICASSO-coloured cap (otype 0x100). */
    void *__capability code_cap = __builtin_cheri_address_set(__builtin_cheri_global_data_get(), (uint64_t)(uintptr_t)host_buf);
    code_cap = __builtin_cheri_bounds_set(code_cap, sizeof(host_buf));
    void *__capability data_cap = __builtin_cheri_cc_set_type(code_cap, 0x100);
    if (!__builtin_cheri_tag_get(code_cap) || !__builtin_cheri_tag_get(data_cap)) { tohost = 7; while (1); }
#else
    uint64_t enclave_base = (uint64_t)(uintptr_t)&tee_enclave_code;
    uint64_t enclave_top  = enclave_base + 8192;             /* code page + data page */
    csrw_tee_cam_idx(0);
    csrw_tee_cam_base(enclave_base);
    csrw_tee_cam_top(enclave_top);
    csrw_tee_cam_color(((uint64_t)1 << 16) | TEE_HUE);

    void *__capability pcc = __builtin_cheri_program_counter_get();
    void *__capability code_cap = __builtin_cheri_address_set(pcc, enclave_base);
    code_cap = __builtin_cheri_bounds_set(code_cap, 8192);
    code_cap = __builtin_cheri_cc_set_type(code_cap, TEE_OTYPE_OF(TEE_HUE));
    void *__capability data_cap = __builtin_cheri_address_set(__builtin_cheri_global_data_get(), enclave_base);
    data_cap = __builtin_cheri_bounds_set(data_cap, 8192);
    data_cap = __builtin_cheri_perms_and(data_cap, ~(uint64_t)0x2);
    data_cap = __builtin_cheri_cc_set_type(data_cap, TEE_OTYPE_OF(TEE_HUE));
    if (!__builtin_cheri_tag_get(code_cap) || !__builtin_cheri_tag_get(data_cap)) { tohost = 7; while (1); }
#endif
#if __CHERI__

    __asm__ volatile(
        "csrr  t0, mstatus            \n"
        "li    t1, 0x1800             \n"
        "not   t1, t1                 \n"
        "and   t0, t0, t1             \n"      /* MPP = U */
        "csrw  mstatus, t0            \n"
        "cllc  ct0, umode_stub        \n"
        "cspecialw mepcc, ct0         \n"
        "cmove ca0, %0                \n"
        "cmove ca1, %1                \n"
        "mret                         \n"
        :: "C"(code_cap), "C"(data_cap) : "t0", "t1", "a0", "a1", "memory");
#endif
    tohost = 3; while (1);
    return 0;
}
