/*
 * Enclave.c — fault-handler validation logic.
 *
 * ecall_benign runs a harmless computation and returns.
 * ecall_fault deliberately makes an out-of-bounds capability access, which
 * CHERI/CAM rejects, raising a synchronous fault inside the enclave. The HMM's
 * tee_enclave_fault handler must deactivate the CAM, scrub the registers, and
 * hand control back to the host with TEE_FAULT_MAGIC — this ecall should NOT
 * return normally.
 */

#include <stdint.h>
#include <stddef.h>
#include "Enclave_t.h"
#include "enclave_malloc.h"

void ecall_benign(void)
{
    volatile unsigned long acc = 0;
    for (unsigned long i = 0; i < 1000; i++)
        acc += i;
    (void)acc;
    print_message("benign ecall completed");
}

void ecall_fault(void)
{
    print_message("fault ecall: about to make an out-of-bounds access");

    /* Allocate a small, tightly-bounded buffer, then derive a pointer far
     * past its upper bound and store through it. With CHERI sub-object /
     * allocation bounds this store is outside the capability's bounds and
     * faults; inside an enclave that fault must be caught by the HMM. */
    volatile uint8_t *buf = malloc(16);
    if (!buf) {
        print_message("malloc failed");
        return;
    }
    volatile uint8_t *bad = buf + 0x100000;   /* 1 MiB past a 16-byte alloc */
    *bad = 0x41;                               /* CHERI length violation */

    /* Must never reach here. */
    print_message("ERROR: fault ecall returned without faulting");
}

/* ecall_touch: read one byte at enclave offset OFF through a DDC-derived
 * capability. Used by the host to probe the controlled-channel defence: the
 * host munmap()s that page first, so the load page-faults inside the enclave.
 * The HMM must divert that fault (tee_enclave_fault), not the kernel. */
void ecall_touch(uint64_t off)
{
    void *ddc = __builtin_cheri_global_data_get();
    volatile uint8_t *p = (volatile uint8_t *)
        __builtin_cheri_address_set(ddc, __builtin_cheri_base_get(ddc) + off);
    uint8_t v = *p;
    (void)v;
    print_message("touch ok");
}
