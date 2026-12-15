/*
 * sgx_trts.c — Trusted runtime (PRISM SGX compatibility layer).
 *
 * Memory isolation is enforced by hardware (HAM hue check + CHERI bounds);
 * these SGX API functions exist for source compatibility only. The HAM only
 * admits an access to an address inside a CAM region if the capability's hue
 * (otype bits 20:15) equals the region's colour; host capabilities are
 * unsealed (otype -1) or carry an application otype with hue 0, so they can
 * never reach enclave memory. Addresses outside every region are open to any
 * capability, which is how the enclave reads the host's marshalling buffers.
 */

#include <stddef.h>
#include <stdint.h>
#include "../include/sgx_trts.h"
#include "../include/enclave_pvt.h"

static int
cap_has_enclave_hue(const void *p)
{
#if __has_feature(capabilities)
    if (!__builtin_cheri_tag_get(p))
        return 0;
    long t = __builtin_cheri_type_get(p);     /* -1 for an unsealed cap */
    return t > 0 && (t >> pvt_tee_id_shift()) != 0;
#else
    (void)p;
    return 0;
#endif
}

/*
 * The enclave is one contiguous, power-of-two-sized and naturally aligned
 * mapping (the CAM region): [mmap base, mmap base + alloc). The host loader
 * places .text at offset 0 of that mapping and the HMM builds the data
 * capability with base = that address (its va_base) and length = alloc, so
 * the data capability's address range IS the mapping; nothing of the enclave
 * lies below its base. The check is address based on purpose: a host (hue-0)
 * capability pointing anywhere into the mapping must count as "within",
 * because the EDL dispatcher uses these checks to refuse marshalling buffers
 * the host placed inside the enclave (the classic SGX edger8r check).
 */
void *__tee_get_data_cap(void);

static void
enclave_range(uintptr_t *lo, uintptr_t *hi)
{
#if __has_feature(capabilities)
    void *dc = __tee_get_data_cap();
    *lo = (uintptr_t)__builtin_cheri_base_get(dc);
    *hi = *lo + (uintptr_t)__builtin_cheri_length_get(dc);
#else
    extern char __text_start[], __enclave_end[];
    *lo = (uintptr_t)__text_start & ~(uintptr_t)0xfff;
    *hi = (uintptr_t)__enclave_end;
#endif
}

int
sgx_is_within_enclave(const void *addr, size_t size)
{
    uintptr_t lo, hi, a = (uintptr_t)__builtin_cheri_address_get(addr);
    enclave_range(&lo, &hi);
    if (size == 0)
        size = 1;
    if (a + size < a)                      /* wrap */
        return 0;
    return a >= lo && a + size <= hi;
}

int
sgx_is_outside_enclave(const void *addr, size_t size)
{
    uintptr_t lo, hi, a = (uintptr_t)__builtin_cheri_address_get(addr);
    enclave_range(&lo, &hi);
    if (size == 0)
        size = 1;
    if (a + size < a)
        return 0;
    if (cap_has_enclave_hue(addr))         /* an enclave-hued cap is never host memory */
        return 0;
    return a + size <= lo || a >= hi;
}
