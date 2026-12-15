/*
 * Enclave.c — dispatch a Juliet test case by index.
 *
 * ecall_run_case(id, is_bad) looks up case #id in the generated table and
 * calls its good() or bad() entry point. A bad UAF/double-free dereferences
 * or re-frees heap memory whose temporal validity the TRTS allocator revoked,
 * raising a CHERI fault the HMM contains (the ecall does not return). A good
 * case returns normally.
 */
#include <stdint.h>
#include "Enclave_t.h"
#include "juliet_cases.h"

/* Allocator reset entries (in libenclave_rt.a): restart the temporal-otype
 * generation and return the heap arena to pristine, so each case runs on a
 * clean slate and a caught fault's residue can't pollute the next case. */
extern void heap_reset(void);
extern void pvt_reset(void);

int ecall_count(void)
{
    return juliet_case_count;
}

void ecall_reset(void)
{
    heap_reset();
    pvt_reset();
}

void ecall_run_case(int id, int is_bad)
{
    if (id < 0 || id >= juliet_case_count)
        return;
    if (is_bad)
        juliet_cases[id].bad();
    else
        juliet_cases[id].good();
}
