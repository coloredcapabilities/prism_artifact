# SGX_SQLite temporal-allocation measurements (PRISM, QEMU)

Workload: the sqllogictest subset used in the paper (`select1`–`select3`, `index_between` with
1/10/100/1000-row tables), converted with `examples/SGX_SQLite/extract.py` and executed one
statement per ECALL. Counters come from the in-enclave allocator (`trts/enclave_pvt.c`):
*peak live* is the maximum number of simultaneously live temporally-tracked objects,
*allocs* the cumulative tracked allocations (all were freed), *sweeps* the number of
in-enclave revocation sweeps. The identifier bound is 2^15 = 32,767 live objects per enclave.

| Test       | Peak live | Allocs (= frees) | Sweeps | Peak / bound |
|------------|----------:|-----------------:|-------:|-------------:|
| select1    |       230 |           58,297 |      1 |        0.7 % |
| select2    |       130 |            9,384 |      0 |        0.4 % |
| select3    |       199 |          101,373 |      3 |        0.6 % |
| ib_1_0     |     1,308 |          740,835 |     22 |        4.0 % |
| ib_10_0    |     1,482 |          829,355 |     25 |        4.5 % |
| ib_100_0   |     1,673 |          847,136 |     26 |        5.1 % |
| ib_1000_0  |     1,539 |          203,329 |      6 |        4.7 % |

All seven runs completed every statement and returned cleanly. Sweeps fire only when the
2^15 fresh identifiers are exhausted (roughly one sweep per 32k allocations), and no run ever
degraded to an untracked (plain hue) allocation.

For comparison, the other evaluated enclaves: CryptoEnclave peaks at 1–4 live objects,
sgx-kmeans (100k points, K=2) at 9.
