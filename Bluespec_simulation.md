# Bluespec simulation: RTL-level evidence without an FPGA

The QEMU part of the artifact runs PRISM on the CHERI-QEMU model. The Bluesim
part builds the actual CHERI-Toooba RTL of the three cores in Table II with the
Bluespec compiler and runs them in **Bluesim**, Bluespec's cycle-accurate
simulator. It is included in the full image (`Dockerfile`) and can also be
built on its own (`Dockerfile.experiment`, below); paths and environment
variables are the same in both. It
shows that the hardware patches (`patches/toooba_prism.patch`) compile and run,
and gives cycle counts that are meaningful, unlike QEMU's, because the pipeline
is the real one. Absolute times are of course not comparable to the FPGA.

## Build

```sh
docker build --network=host -f Dockerfile.experiment -t prism-sim .   # ~3 h, 2 GB (or use the full image `prism`)
docker run -it --name prism-sim-run prism-sim
```

The build installs bsc 2024.07, clones PICASSO's colored-toooba (whose history
contains upstream CHERI-Toooba `a8299cfc01896`) and builds three simulator
binaries from the same clone:

| binary (env var) | RTL |
|---|---|
| `exe_HW_sim_baseline` (`SIM_BASELINE`) | upstream CHERI-Toooba `a8299cfc01896` |
| `exe_HW_sim_picasso` (`SIM_PICASSO`) | colored-toooba `912bd0a9` + colored-cheri-cap-lib `4efb9c88` (PICASSO) |
| `exe_HW_sim_prism` (`SIM_PRISM`) | + `toooba_prism.patch` (PRISM: HAM, `cinvoke`/`texit`, HMM CSRs) |

## MiBench cycle overhead (E6, C6)

**Claim (C6) [Performance (RTL simulation)]:** PRISM's HAM check on every fetch and load/store costs no cycles for
code that runs with no hue active; PRISM's overhead over the baseline is the
same as PICASSO's (Sec. VI.A reports this on SPEC CPU 2006 on the FPGA, geomean
1.06x vs 1.05x; SPEC is licensed, MiBench is the reproducible stand-in).

**Resources:** ~5 human-minutes + 2-4 compute-hours (15 bare-metal MiBench
programs x 3 cores in Bluesim).

```sh
# inside the prism-sim container
cd ~/bench && ./run_mibench.sh            # all three cores, then the comparison
./run_mibench.sh prism                    # a single core
python3 compare_mibench.py bench_log/mibench_baseline.csv bench_log/mibench_picasso.csv bench_log/mibench_prism.csv
```

`run_mibench.sh` runs `Tests/Run_benchmarks.py` of the Toooba tree against each
simulator, extracts `cycles, instructions` per benchmark from the `instret`
line of each log into `bench_log/mibench_<core>.csv`, and
`compare_mibench.py` prints per-benchmark cycles, the overhead factors
PICASSO/baseline and PRISM/baseline, the PRISM/PICASSO ratio and their
geometric means.

**Result (our run, 2026-12-09; [`dataset/mibench/`](./dataset/mibench/)):**
all 15 benchmarks pass on all three cores; PRISM is **cycle-identical to
PICASSO on every benchmark** (ratio 1.000), i.e. the HAM check on every fetch
and load/store costs no cycles when no hue is active, and both add 1.3%
geomean over the baseline (the PICASSO colour checks). Instruction counts are
identical across the three cores. Expected tolerance when reproducing: none;
Bluesim is deterministic, so the table should match exactly.

<details>
<summary>Expected output (comparison table)</summary>

```
benchmark          base cycles  PICASSO cycles  PRISM cycles  PICASSO x  PRISM x  PRISM/PICASSO
adpcm_decode         3,325,012       3,380,972     3,380,972      1.017    1.017          1.000
adpcm_encode         3,048,620       3,083,658     3,083,658      1.011    1.011          1.000
aes                     74,548          75,133        75,133      1.008    1.008          1.000
bitcount             2,632,864       2,632,886     2,632,886      1.000    1.000          1.000
blowfish             1,393,763       1,465,512     1,465,512      1.051    1.051          1.000
crc                     14,435          14,509        14,509      1.005    1.005          1.000
dijkstra             1,427,512       1,432,030     1,432,030      1.003    1.003          1.000
limits                   4,434           4,436         4,436      1.000    1.000          1.000
patricia             1,610,777       1,632,902     1,632,902      1.014    1.014          1.000
picojpeg             2,038,299       2,074,049     2,074,049      1.018    1.018          1.000
qsort                  514,081         513,281       513,281      0.998    0.998          1.000
randmath                38,221          38,601        38,601      1.010    1.010          1.000
rc4                     67,938          68,072        68,072      1.002    1.002          1.000
rsa                     49,450          52,004        52,004      1.052    1.052          1.000
sha                  1,464,582       1,474,223     1,474,223      1.007    1.007          1.000
geomean                                                           1.013    1.013          1.000
```

</details>

## Bare-metal HAM, `cinvoke`/`texit` tests on the RTL (E6, C7)

**Claim (C7) [Hardware mechanisms (RTL simulation)]:** the hardware mechanisms of Sec. IV and V.A work on the RTL
exactly as the QEMU model and the firmware assume: a HAM entry programmed
through the HMM CSRs is activated by `cinvoke` on a hue-sealed capability pair
and deactivated by `texit`; while a hue is active, loads, stores and fetches by
hue capabilities outside the entry are denied with access faults, and after
`texit` hue-less accesses to the region are denied, from U-mode and from
S-mode alike; only M-mode (the HMM) is exempt; a `cinvoke`+`texit` round trip
costs tens of cycles, not a trap; and the HAM check costs no cycles while a
hue is active either.

[`rtl_tests/`](./rtl_tests/) holds 29 bare-metal programs (sources in
`rtl_tests/src/`, table in [`rtl_tests/README.md`](./rtl_tests/README.md)).
Each runs in M-mode on the simulated core, programs a HAM entry via CSRs
0x393-0x396, seals code and data capabilities with the enclave's hue
(`ccsettype`, otype `hue << 15`), enters with `cinvoke`, leaves with `texit`
and reports through the `tohost` word: `1` = PASS, other odd values are the
failure codes in each source header. `tee_umode_conf` is the confinement test:
it drops to U-mode before `cinvoke` so that the HAM check is not bypassed by
the M-mode exemption, and expects load/store access faults (causes 5 and 7)
for hue-capability accesses outside the region and for a hue-less read of the
region after `texit`. `tee_transition_cycles` measures 1000 `cinvoke`+`texit`
round trips against 1000 plain `cjalr`+`cret` calls with `rdcycle`.
`tee_smode_conf` repeats the confinement test from S-mode, the privilege level
of the OS. `tee_ham_active_cost` and its variants time one load/add/store loop
over a 2 KB buffer (32 passes, 8192 accesses) in U-mode as the host through a
plain capability and inside an enclave through the hue capability on an
in-region page, after a warm-up pass of both.

**Resources:** ~5 human-minutes + ~10 compute-minutes for the PRISM core (29
programs, a few seconds each). The PICASSO negative control takes ~90
compute-minutes because the programs that hang without the HAM CSRs run to the
600 s timeout.

```sh
# inside the prism-sim container
~/rtl/run_tee_rtl_tests.sh ~/rtl_tests                       # PRISM core (SIM defaults to $SIM_PRISM)
SIM=$SIM_PICASSO ~/rtl/run_tee_rtl_tests.sh ~/rtl_tests      # negative control: core without the HAM
```

**Result (our run; [`dataset/rtl_tests/`](./dataset/rtl_tests/)):** on the
PRISM core all 29 tests PASS. The transition test reports

| transition | cycles per iteration |
|---|---|
| `cinvoke` + `texit` round trip (hue activation, PCC/DDC switch, return) | 55 |
| plain `cjalr` + `cret` call | 12 |

so an enclave entry/exit pair costs 43 cycles more than a function call,
without any trap to the HMM. The HAM-cost tests report (cycles for the whole
loop, including the one `cjalr`+`cret` or `cinvoke`+`texit` around it):

| variant | host loop (no hue) | same loop, hue active |
|---|---|---|
| `tee_ham_active_cost_ld`, loads only | 25,030 | 25,039 |
| `tee_ham_active_cost_st`, stores only | 25,030 | 25,039 |
| `tee_ham_active_cost_sp`, load and store to different lines | 25,096 | 25,106 |
| `tee_ham_active_cost_eo`, load+store same line, buffer at page offset 64 | 25,096 | 25,102 |
| `tee_ham_active_cost`, load+store same line, buffer at page offset 0 | 25,096 | **33,265** |
| `tee_ham_active_cost_cc`, host only: plain vs PICASSO-coloured capability (no HAM) | 25,096 | 25,096 (coloured) |

In every placement but one the hue-active loop costs the same as the host
loop, the difference being the 9 or 10 cycles of the transition itself; the
PICASSO-coloured control shows the same on both cores. The one exception is
reproducible and specific: a load+store loop whose buffer starts exactly at
the second page of the region (offset 0) costs 8,169 cycles more, about 255
cycles per pass over the buffer. Shifting the buffer by 8 bytes, 64 bytes,
1 KB or 2 KB, or splitting loads and stores across lines, removes it. The
simulation logs show identical numbers of flushes, redirects and L1 requests
in the slow and fast runs, so the time is spent stalled between issue and the
L1 cache; we have not root-caused it and report it as observed. The MiBench
numbers of E6 are not affected (no hue active); the FPGA application timings
of Sec. VI.A include whatever this costs on real code.

On the PICASSO core no HAM test passes: the first `csrw` to a HAM CSR is an
illegal instruction, so no program reaches `cinvoke` (`SUMMARY: 1 passed, 28
failed`; the one pass is the HAM-free `tee_ham_active_cost_cc` control). Bluesim
is deterministic; the per-test results and the cycle counts should match
exactly.

<details>
<summary>Expected output (PRISM core)</summary>

```
test                       result tohost / note
tee_after_branch           PASS   tohost=1
tee_b2b                    PASS   tohost=1
tee_branch                 PASS   tohost=1
tee_cinvoke_texit          PASS   tohost=1
tee_cjalr_link             PASS   tohost=1
tee_color_switch           PASS   tohost=1
tee_compute                PASS   tohost=1
tee_csr_readback           PASS   tohost=1
tee_epoch_exhaust          PASS   tohost=1
tee_ham_active_cost_cc     PASS   host loop through PICASSO-coloured cap = 25096 cycles, through plain cap = 25096 cycles (no HAM involved)
tee_ham_active_cost        PASS   loop in enclave (hue active) = 33265 cycles, same loop as host (no hue) = 25096 cycles
tee_ham_active_cost_eo     PASS   loop in enclave (hue active) = 25102 cycles, same loop as host (no hue) = 25096 cycles
tee_ham_active_cost_ld     PASS   loop in enclave (hue active) = 25039 cycles, same loop as host (no hue) = 25030 cycles
tee_ham_active_cost_sp     PASS   loop in enclave (hue active) = 25106 cycles, same loop as host (no hue) = 25096 cycles
tee_ham_active_cost_st     PASS   loop in enclave (hue active) = 25039 cycles, same loop as host (no hue) = 25030 cycles
tee_heavy_mem              PASS   tohost=1
tee_ld_after               PASS   tohost=1
tee_max_cam                PASS   tohost=1
tee_mixed_access           PASS   tohost=1
tee_mmode_bypass           PASS   tohost=1
tee_multi_enclave          PASS   tohost=1
tee_ocall_loop             PASS   tohost=1
tee_pressure               PASS   tohost=1
tee_rapid                  PASS   tohost=1
tee_redirect_stress        PASS   tohost=1
tee_smode_conf             PASS   tohost=1
tee_store_burst            PASS   tohost=1
tee_transition_cycles      PASS   cinvoke+texit round trip = 55 cycles/iter, plain cjalr+cret call = 12 cycles/iter
tee_umode_conf             PASS   tohost=1
SUMMARY: 29 passed, 0 failed, core=exe_HW_sim_prism
```

</details>

The tests can also be loaded on the FPGA unchanged (they are plain GFE
bare-metal ELFs); the HMM uses the same CSR programming sequence.
