# PVT Fuzz Test — Technical Notes

## Purpose
Tests the PRISM temporal-safe heap allocator (dlmalloc_nonreuse + PVT colour
stamping) with random malloc/free/realloc sequences and deliberate use-after-free
probes that must fault.

## Allocator Facts Used

**Heap configuration** (trts/Makefile, `HEAP_SIZE` / `HEAP_SIZE_SMALL`):
- libenclave_rt.a: 32 MB (0x2000000), used by the SGX applications
- libenclave_rt_small.a: 1 MB (0x100000) — this test uses small
- Every malloc result is CSetBounds'd to its allocation (CHERI_SET_BOUNDS) and stamped with a temporal otype
- Maximum safe allocation: ~512 KB (capped to fit multiple objects)

**Temporal safety model** (trts/enclave_pvt.c, allocation-model comment):
- Monotonic tags: pvt_high_water++ until exhausted, then batch sweep reclaims dead slots
- PVT bitmap: bit=0 live, bit=1 revoked/dead; hardware checks on every load/store
- Revocation: `pvt_mark_dead` sets bit + fence; stale caps fault immediately
- Slot reuse: only after `pvt_sweep` clears memory-resident stale caps (not on every free)

**Double-free handling** (`free` in trts/enclave_dlmalloc.c; `pvt_free_slot` in trts/enclave_pvt.c):
- `pvt_free_slot` returns NULL if slot already dead → `free()` returns early (safe no-op)
- Enclave remains usable (no trap, no heap corruption)

**Realloc behavior** (`realloc` in trts/enclave_dlmalloc.c):
- Guards against realloc of an already-freed temporal cap (double-free variant)
- If size forces move, old pointer gets new otype and old otype is revoked → old cap faults

**Page granularity**: PVT bitmap tracks per-otype (1 slot = 1 otype), not per-page; otypes
are assigned per allocation regardless of size (`pvt_alloc_slot`).

## Test Cases

**[1] Random alloc/free/realloc**: Proves memory integrity under fuzzing (4x3000 ops
default; patterns survive malloc→write→free→realloc round-trip). Uses xorshift64 PRNG,
up to 64 live slots, sizes 1–64 KB (log-distributed), caps live bytes to 512 KB.

**[2] No overlap or bad caps**: Checks CHERI tag=1, bounds ≥ requested size, no overlap
with other live slots. Covered by [1] checks in Enclave.c.

**[3] UAF probes**: 5 probes (sizes 16, 4096, 70000, 256 write, realloc) → all must
return SGX_ERROR_ENCLAVE_LOST (TEE_FAULT_MAGIC path in urts/sgx_urts.c) and increment `__prism_faults`
(urts/ecall_table.h). Enclave remains usable after each fault (the HMM only deactivates the CAM entry; the next cinvoke re-activates it and dispatches as a first entry).

**[4] Double free**: malloc, free, free again → safe no-op per `pvt_free_slot` returning
NULL (second free early-returns). Then allocates+frees another object to prove usability.

**[5] Heap exhaustion**: Loop malloc(64 KB) until NULL (expected ≤40 iters for 1 MB heap),
then free all and re-malloc 64 KB. Observed: returns NULL after 2 iterations because the purecap dlmalloc keeps each 128 KB system segment separate and the fuzz left the arena cut into segments; after freeing, a 64 KB malloc succeeds again.

**[6] Ping**: Trivial ECALL returns 42 → proves enclave is still live after all faults.

## VERIFY ON GUEST

```bash
cd /root/pvt_fuzz_test
./pvt_fuzz_app              # default: 4 rounds x 3000 ops, seeds 1-4
./pvt_fuzz_app --ops 5000   # more ops per round
./pvt_fuzz_app --rounds 10  # more rounds
```

Expected output:
```
=== PRISM PVT fuzz test ===
Enclave created (eid=...)
[1] random malloc/free/realloc 4x3000 ops, patterns intact (max live ... bytes) : PASS
[2] no overlapping or untagged allocations in 4 rounds : PASS
[3] UAF probes: 16/4096/70000 read + 256 write + realloc all fault : PASS
[4] double free: safe no-op, enclave usable : PASS
[5] heap exhaustion: NULL after N x 64KB (<=40), realloc OK : PASS
[6] enclave still usable (ping=42) : PASS
Summary: 6 passed, 0 failed
colours used: 1
=== ALL PASS ===
```

Failure modes to watch for:
- [1]/[2] negative return: pattern corruption, overlap, or untagged cap (bug in allocator)
- [3] no SGX_ERROR_ENCLAVE_LOST: temporal check not enforcing (HAM/PVT misconfiguration)
- [4] fault on double-free: allocator not guarding (expected no-op: `pvt_free_slot` returns NULL for a dead slot)
- [5] iters > 40: heap size changed or allocator overhead grew

## Bugs Found

This test found that an out-of-memory malloc inside an enclave FAULTED instead of returning NULL: three NULL dereferences on dlmalloc_nonreuse's failure path (bound_ptr did CSetBounds on NULL and wrote mem2chunk(NULL)->pad; the post-allocation dirty-bit/accounting block in dlmalloc_internal and the accounting in internal_memalign dereferenced mem2chunk(NULL)). Fixed in trts/dlmalloc_nonreuse.c; enclave_dlmalloc.c now also reports arena exhaustion through the `__pvt_debug` hook.

The segment-fragmentation behavior is by design: the purecap dlmalloc allocates from the OS (enclave_mmap) in 128 KB segments and never merges them. If the arena is fragmented by a mix of allocations, later large requests may fail even when total free space > request size.
