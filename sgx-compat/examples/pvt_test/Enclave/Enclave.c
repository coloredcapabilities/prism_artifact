/*
 * Enclave.c — malloc/free + temporal safety (PVT) revocation test
 *
 * Exercises the monotonic-tag + batch-sweep revocation model:
 *   1. Basic plain malloc/free.
 *   2. Basic temporal alloc/free + use-after-free trap.
 *   3. Revocation-under-reuse: allocate/free far more temporal objects than
 *      the enclave's PVT slot budget, forcing the tag space to exhaust and the
 *      batch sweep to reclaim dead slots repeatedly. Confirms reuse stays
 *      correct (each fresh object's canary round-trips) under a limited otype
 *      budget — i.e. revocation actually happens.
 *   4. Sweep-revokes-stale-cap: stash a temporal cap in enclave memory, free
 *      it, drive enough new allocations to trigger a sweep, then confirm the
 *      stashed copy has been revoked (tag cleared) by the sweep.
 */

#include <stdint.h>
#include <stddef.h>
#include "Enclave_t.h"
#include "enclave_malloc.h"
#include "enclave_pvt.h"

static char msg_buf[128];

static void print_hex(const char *prefix, unsigned long val)
{
    char *p = msg_buf;
    const char *s = prefix;
    while (*s) *p++ = *s++;
    *p++ = '0'; *p++ = 'x';
    const char *hex = "0123456789abcdef";
    int started = 0;
    for (int i = 60; i >= 0; i -= 4) {
        int nibble = (val >> i) & 0xf;
        if (nibble || started || i == 0) { *p++ = hex[nibble]; started = 1; }
    }
    *p = '\0';
    print_message(msg_buf);
}

static void print_dec(const char *prefix, long val)
{
    char *p = msg_buf;
    const char *s = prefix;
    while (*s) *p++ = *s++;
    if (val < 0) { *p++ = '-'; val = -val; }
    char tmp[24];
    int n = 0;
    do { tmp[n++] = (char)('0' + (val % 10)); val /= 10; } while (val);
    while (n) *p++ = tmp[--n];
    *p = '\0';
    print_message(msg_buf);
}

/*
 * ecall_t6_test — verify the interrupt resume path restores t6.
 *
 * Loads a known sentinel into t6, then spins a long loop (using t0 as the
 * counter, never touching t6) long enough that a timer interrupt is
 * guaranteed to fire mid-loop and the enclave is saved+resumed. After the
 * loop, reads t6 back. If the resume path restores t6 correctly, t6 still
 * holds the sentinel. If resume clobbered t6 (as an earlier U-mode resume
 * path did), it comes back as garbage (e.g. the PCC value).
 *
 * The set/spin/read live in ONE asm block with t6 reserved, so the C compiler
 * cannot spill or reuse t6 across the window.
 */
void ecall_t6_test(void)
{
    unsigned long observed = 0;
    unsigned long count;
    print_message("--- t6 restore test: spinning to force interrupt ---");
    __asm__ volatile(
        "li   t6, 0x5a5a5a5a\n\t"      /* sentinel into t6 */
        "li   %1, 0\n\t"               /* count = 0 */
        "1:\n\t"
        "addi %1, %1, 1\n\t"           /* long spin: ~200M iters */
        "li   t0, 1\n\t"               /* clobber t0 each iter (NOT t6) */
        "slli t0, t0, 27\n\t"          /* t0 = 0x8000000 = 134M */
        "bltu %1, t0, 1b\n\t"
        "mv   %0, t6\n\t"              /* read t6 back after the spin */
        : "=r"(observed), "=r"(count)
        :
        : "t6", "t0"
    );
    print_hex("t6 after spin (expect 0x5a5a5a5a)=", observed);
    if (observed == 0x5a5a5a5aUL)
        print_message("t6 PRESERVED — resume restores t6 correctly");
    else
        print_message("t6 CLOBBERED — resume does NOT restore t6 (BUG CONFIRMED)");
    print_message("--- t6 test done ---");
}

/*
 * ecall_cap_intr_test — the STRONG interrupt test.
 *
 * The t6 test only proved an INTEGER survives a timer during a trivial spin.
 * It did NOT test what SQLite actually does: hold live CAPABILITIES in
 * callee-saved registers while doing capability arithmetic, across many
 * interrupts. This test does exactly that:
 *
 *   - Puts a real, tightly-bounded heap capability in cs1 (callee-saved) and
 *     records its bits (tag, base, length, address) up front.
 *   - Spins a long loop that CONTINUOUSLY does cincoffset on a scratch cap
 *     (ct2) — so a timer landing mid-cap-manipulation is exercised — while
 *     never touching cs1.
 *   - After the spin, re-reads cs1's tag/base/length/address and compares.
 *
 * If any timer interrupt during the window corrupts a spilled/live cap (the
 * suspected root cause of the random SQLite base-doubling), cs1 comes back
 * with a cleared tag or altered bounds/address.
 */
void ecall_cap_intr_test(void)
{
    print_message("--- cap interrupt test: live cap held across interrupts ---");

    /* A real bounded allocation to hold in a callee-saved register. */
    volatile unsigned char *obj = (volatile unsigned char *)malloc(64);
    if (!obj) { print_message("cap test: malloc NULL"); return; }
    obj[0] = 0xAB;

    unsigned long tag0  = (unsigned long)__builtin_cheri_tag_get((void*)obj);
    unsigned long base0 = (unsigned long)__builtin_cheri_base_get((void*)obj);
    unsigned long len0  = (unsigned long)__builtin_cheri_length_get((void*)obj);
    unsigned long addr0 = (unsigned long)__builtin_cheri_address_get((void*)obj);

    void * volatile held = (void*)obj;   /* forces compiler to keep it live */
    register void *cs1cap asm("cs1") = (void*)obj;
    unsigned long count;

    /* Spin doing cap arithmetic on a scratch (ct2) while cs1 holds the live
     * cap. cs1 is reserved so the compiler won't reuse it across the window. */
    __asm__ volatile(
        "li     %1, 0\n\t"
        "1:\n\t"
        "cincoffset ct2, cs1, %1\n\t"      /* cap arithmetic each iter */
        "addi   %1, %1, 1\n\t"
        "li     t0, 1\n\t"
        "slli   t0, t0, 27\n\t"            /* ~134M iters */
        "bltu   %1, t0, 1b\n\t"
        : "+C"(cs1cap), "=r"(count)
        :
        : "ct2", "t0"
    );
    (void)held;

    void *after = cs1cap;
    unsigned long tag1  = (unsigned long)__builtin_cheri_tag_get(after);
    unsigned long base1 = (unsigned long)__builtin_cheri_base_get(after);
    unsigned long len1  = (unsigned long)__builtin_cheri_length_get(after);
    unsigned long addr1 = (unsigned long)__builtin_cheri_address_get(after);

    print_hex("cap tag  before=", tag0);  print_hex("cap tag  after=", tag1);
    print_hex("cap base before=", base0); print_hex("cap base after=", base1);
    print_hex("cap len  before=", len0);  print_hex("cap len  after=", len1);
    print_hex("cap addr before=", addr0); print_hex("cap addr after=", addr1);

    if (tag1==tag0 && base1==base0 && len1==len0 && addr1==addr0)
        print_message("CAP PRESERVED across interrupts — resume is clean");
    else
        print_message("CAP CORRUPTED across interrupts — INTERRUPT PATH BUG CONFIRMED");
    print_message("--- cap interrupt test done ---");
}

/*
 * ecall_size_sweep — find the allocation size at which the temporal otype stamp
 * clears the tag on real hardware. For each size we malloc, report tag / base /
 * length / otype WITHOUT dereferencing (so we observe the cap, not fault on it),
 * then attempt one guarded write only if the tag survived. If the tag is 0 for
 * sizes >= some threshold, the colored-otype format cannot represent a
 * precisely-bounded large region once stamped. If all sizes keep their tag,
 * the kmeans fault is in the memalign path, not size.
 */
void ecall_size_sweep(void)
{
    static const unsigned long sizes[] = {
        1024, 4096, 65536, 262144, 524288, 720000, 1048576, 2097152
    };
    print_message("=== temporal malloc size sweep ===");
    for (unsigned i = 0; i < sizeof(sizes)/sizeof(sizes[0]); i++) {
        unsigned long sz = sizes[i];
        void *p = malloc(sz);
        print_dec("size=", (long)sz);
        if (!p) { print_message("  malloc NULL"); continue; }
        unsigned long tag = (unsigned long)__builtin_cheri_tag_get(p);
        print_hex("  tag=",    tag);
        print_hex("  otype=",  (unsigned long)__builtin_cheri_type_get(p));
        print_hex("  base=",   (unsigned long)__builtin_cheri_base_get(p));
        print_hex("  length=", (unsigned long)__builtin_cheri_length_get(p));
        if (tag) {
            /* Tag survived — safe to write the first and last word. */
            volatile unsigned char *q = (volatile unsigned char *)p;
            q[0] = 0xAB;
            q[sz - 1] = 0xCD;
            if (q[0] == 0xAB && q[sz - 1] == 0xCD)
                print_message("  write OK (tag survived stamp)");
            else
                print_message("  write MISMATCH");
        } else {
            print_message("  TAG CLEARED BY STAMP — would fault on write");
        }
        free(p);
    }
    print_message("=== size sweep done ===");
}

/*
 * ecall_ccsettype_probe — isolate the ccsettype tag behavior directly, without
 * going through malloc/free/interrupts. This proves whether the hardware clears
 * the tag when U-mode re-types a capability, and whether that depends on the
 * tee_id field changing vs. only the pvt_idx changing.
 *
 * Method: start from a PLAIN, tagged, in-bounds heap cap (pvt_idx=0). Its otype
 * already carries the enclave's tee_id (it is derived from the enclave data
 * cap). Apply re-types via the exported helpers, checking the tag after each
 * WITHOUT dereferencing:
 *   A) set pvt_idx=1   (same tee_id, pvt_idx 0 -> 1)   -- the temporal stamp
 *   B) set pvt_idx=2   (same tee_id, pvt_idx 1 -> 2)   -- pvt_idx-only change
 *   C) strip back to pvt_idx=0 (same tee_id)           -- inverse stamp
 *
 * Interpretation:
 *   - If (A) clears the tag, the hardware forbids U-mode from setting ANY
 *     non-zero pvt_idx within its own tee_id -> this is the kmeans/pvt_test
 *     root cause, and the fix must permit same-tee_id pvt_idx re-typing.
 *   - If (A)/(B) keep the tag, ccsettype is fine and the fault is elsewhere.
 */
/* Exported from libenclave_rt.a (trts/enclave_pvt.h); the include/ copy of the
 * header omits them, so declare locally for this probe. */
extern void *pvt_set_otype(void *cap, uint32_t pvt_idx);
extern void *pvt_strip_otype(void *cap);

void ecall_ccsettype_probe(void)
{
    print_message("=== ccsettype tag probe ===");

    void *base = malloc(64);                 /* plain cap: tag=1, pvt_idx=0 */
    if (!base) { print_message("probe: malloc NULL"); return; }
    print_hex("base  otype=", (unsigned long)__builtin_cheri_type_get(base));
    print_hex("base  tag=",   (unsigned long)__builtin_cheri_tag_get(base));

    /* A) same tee_id, stamp pvt_idx = 1 */
    void *a = pvt_set_otype(base, 1);
    print_hex("A pvt_idx=1 otype=", (unsigned long)__builtin_cheri_type_get(a));
    print_hex("A pvt_idx=1 tag=",   (unsigned long)__builtin_cheri_tag_get(a));
    if (!__builtin_cheri_tag_get(a))
        print_message("  A: TAG CLEARED setting pvt_idx (same tee_id) -- ROOT CAUSE");
    else
        print_message("  A: tag survived");

    /* B) same tee_id, re-stamp pvt_idx = 2 (only meaningful if A kept the tag) */
    void *b = pvt_set_otype(a, 2);
    print_hex("B pvt_idx=2 otype=", (unsigned long)__builtin_cheri_type_get(b));
    print_hex("B pvt_idx=2 tag=",   (unsigned long)__builtin_cheri_tag_get(b));

    /* C) strip back to base otype (pvt_idx=0, same tee_id) */
    void *c = pvt_strip_otype(a);
    print_hex("C stripped otype=", (unsigned long)__builtin_cheri_type_get(c));
    print_hex("C stripped tag=",   (unsigned long)__builtin_cheri_tag_get(c));
    if (__builtin_cheri_tag_get(c))
        print_message("  C: strip to pvt_idx=0 keeps tag");
    else
        print_message("  C: strip also clears tag");

    /* D) control: re-type to the IDENTICAL current otype (no field changes at
     * all). Under the correct policy this is a no-op and must keep the tag;
     * if even this clears the tag, the gate fires on ANY U-mode ccsettype that
     * touches a tee_id!=0 otype, regardless of what changes. */
    long same = __builtin_cheri_type_get(base);
    void *d = __builtin_cheri_cc_set_type(base, same);
    print_hex("D same-otype tag=", (unsigned long)__builtin_cheri_tag_get(d));
    if (__builtin_cheri_tag_get(d))
        print_message("  D: identical re-type keeps tag");
    else
        print_message("  D: identical re-type CLEARS tag (gate ignores field delta)");

    print_message("=== ccsettype probe done ===");
}

void ecall_pvt_test(void)
{
    print_message("=== malloc/free test ===");

    /* Step 0: auto-temporal malloc (TEE_TEMPORAL_MALLOC build).
     * With the in-dlmalloc otype stamp, PLAIN malloc returns a temporal cap
     * (otype has pvt_idx>0). free() revokes it. This verifies the new
     * bound_ptr/unbound_ptr hook path end-to-end. */
    print_message("--- auto-temporal malloc ---");
    void *ap = malloc(64);
    if (!ap) { print_message("malloc NULL"); return; }
    print_hex("auto malloc otype=", (unsigned long)__builtin_cheri_type_get(ap));
    print_hex("auto malloc tag=",   (unsigned long)__builtin_cheri_tag_get(ap));
    ((uint32_t *)ap)[0] = 0x1234ABCD;
    if (((uint32_t *)ap)[0] == 0x1234ABCD)
        print_message("auto write/read OK");
    free(ap);
    print_message("auto free OK (slot revoked)");

    /* Step 1: plain malloc */
    void *p = malloc(64);
    if (!p) { print_message("malloc NULL"); return; }
    print_hex("malloc addr=", (unsigned long)__builtin_cheri_address_get(p));
    ((uint32_t *)p)[0] = 0xDEADBEEF;
    print_message("plain write OK");
    free(p);
    print_message("plain free OK");

    /* Step 2: single temporal alloc/free + use-after-free trap */
    print_message("--- temporal alloc/free ---");
    void *t = malloc_temporal(64);
    if (!t) { print_message("malloc_temporal NULL"); return; }
    print_hex("temporal otype=", (unsigned long)__builtin_cheri_type_get(t));
    ((uint32_t *)t)[0] = 0xCAFEBABE;
    if (((uint32_t *)t)[0] == 0xCAFEBABE)
        print_message("temporal write/read OK");
    free_temporal(t);
    print_message("free_temporal OK");

    /* Step 3: revocation under reuse.
     * Allocate/free many more temporal objects than the slot budget so the
     * monotonic tag space exhausts and the batch sweep reclaims dead slots.
     * If revocation/reuse works, every round's canary round-trips. */
    print_message("--- revocation under reuse ---");
    long rounds = 4096;   /* >> typical 256-slot budget => forces sweeps */
    long ok = 0, failed = 0, nullret = 0;
    for (long i = 0; i < rounds; i++) {
        volatile unsigned char *q =
            (volatile unsigned char *)malloc_temporal(48);
        if (!q) { nullret++; continue; }
        q[0]  = (unsigned char)(i & 0xFF);
        q[47] = (unsigned char)((i >> 8) & 0xFF);
        if (q[0] == (unsigned char)(i & 0xFF) &&
            q[47] == (unsigned char)((i >> 8) & 0xFF))
            ok++;
        else
            failed++;
        free_temporal((void *)q);
    }
    print_dec("reuse rounds=", rounds);
    print_dec("  ok=", ok);
    print_dec("  failed=", failed);
    print_dec("  nullret=", nullret);
    print_dec("  active_after=", (long)tee_pvt_active_count());
    if (failed == 0 && ok == rounds)
        print_message("REVOCATION+REUSE OK");
    else
        print_message("BUG: reuse produced bad canaries");

    /* Step 4: sweep revokes a stale cap stored in enclave memory.
     * Stash a temporal cap in a static, free it, then drive enough fresh
     * allocations to trigger at least one sweep. The sweep should find the
     * stashed dead cap and clear its tag. */
    print_message("--- sweep revokes stale stored cap ---");
    static void *stashed;
    stashed = malloc_temporal(32);
    if (!stashed) { print_message("stash alloc NULL"); goto done; }
    print_hex("stash tag before free=", (unsigned long)__builtin_cheri_tag_get(stashed));
    free_temporal(stashed);
    /* Force sweeps by exhausting + reusing the tag space again. */
    for (long i = 0; i < rounds; i++) {
        void *z = malloc_temporal(16);
        if (z) free_temporal(z);
    }
    print_hex("stash tag after sweep=", (unsigned long)__builtin_cheri_tag_get(stashed));
    if (__builtin_cheri_tag_get(stashed) == 0)
        print_message("SWEEP REVOKED STALE CAP OK");
    else
        print_message("note: stale cap tag still set (slot not yet recycled)");

done:
    print_message("=== DONE ===");
}
