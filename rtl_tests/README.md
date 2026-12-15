# Bare-metal RTL tests for the HAM, `cinvoke` and `texit`

Thirty-six bare-metal programs that exercise PRISM's hardware directly on the
CHERI-Toooba RTL in Bluesim (and, unchanged, on the FPGA): they run in M-mode,
program a Hue-Addressed Memory (HAM) entry through the HMM CSRs (0x393-0x396),
build hue-sealed code and data capabilities with `ccsettype`, enter the
enclave with `cinvoke`, leave with `texit`, and report through the `tohost`
word (`1` = PASS, other odd values = the failure code documented in each
source header). Sources are in `src/`, prebuilt ELFs are in this directory,
`build_tee_tests.sh` rebuilds them.

| test | what it checks |
|---|---|
| `tee_cinvoke_texit` | HAM entry programmed via CSRs, `cinvoke` activates the hue and jumps, `texit` returns and deactivates it |
| `tee_csr_readback` | HAM CSR programming and readback (base, top, colour, valid/active bits) |
| `tee_multi_enclave`, `tee_b2b`, `tee_color_switch` | two to four enclaves with different hues entered in sequence / back to back / rapidly |
| `tee_max_cam` | all 64 HAM entries programmed, one activated |
| `tee_compute`, `tee_heavy_mem`, `tee_mixed_access`, `tee_store_burst` | real ALU and memory work (byte to double-word accesses, bursts) inside the enclave through the hue data capability |
| `tee_branch`, `tee_after_branch`, `tee_cjalr_link` | branches, loops and `cjalr` inside the enclave; `cinvoke` right after branches; link register with a hue PCC |
| `tee_rapid`, `tee_pressure`, `tee_redirect_stress`, `tee_epoch_exhaust`, `tee_ocall_loop`, `tee_ld_after` | pipeline stress: rapid re-entry, ALU pressure before `cinvoke`, commit-stage redirects, epoch recycling over 64 round trips, OCALL-style loops, a load right after return |
| `tee_mmode_bypass` | M-mode (the HMM) is exempt from the HAM check |
| `tee_umode_conf` | **confinement and re-locking in U-mode**: the enclave runs at U-mode; a hue-capability load and store outside the region are denied (load/store access fault, causes 5 and 7), and after `texit` a hue-less read of the region is denied (cause 5) |
| `tee_smode_conf` | **confinement from S-mode (OS privilege)**: same as `tee_umode_conf` with the stub and enclave at S-mode (`satp` = 0, `medeleg` = 0): the OS privilege level is not exempt from the HAM, only M-mode is |
| `tee_ham_active_cost` (+ `_ld`, `_st`, `_sp`, `_eo`, `_cc`) | **cost of the HAM check while a hue is active**: the same load/add/store loop over 2 KB, timed with `rdcycle` in U-mode as the host (plain capability) and inside an enclave (hue active, hue capability, in-region page), after one warm-up pass. `_ld` loads only, `_st` stores only, `_sp` load and store to different lines, `_eo` enclave buffer shifted by one line, `_cc` host only through a PICASSO-coloured capability (no HAM; also runs on the PICASSO core). Result word `[63:32]` enclave (or coloured) cycles, `[31:8]` host cycles, `[7:0]` = 1 |
| `tee_transition_cycles` | **transition cost**: cycles per `cinvoke`+`texit` round trip versus a plain `cjalr`+`cret` call, 1000 iterations each, reported in the `tohost` word (`[63:32]` round-trip cycles, `[31:8]` call cycles, `[7:0]` = 1) |

Encoding notes: the hue of an enclave `h` is carried in the top `id_width`
bits of the 21-bit otype, i.e. capabilities are sealed with otype `h << 15`
(`TEE_OTYPE_OF(h)` in the sources, default `id_width` 6), while the HAM colour
CSR takes the bare hue `h`. Enclave regions must be whole pages (the end
symbols are page-aligned); the HMM never programs smaller regions.

Build (needs the CHERI SDK and the bare-metal newlib sysroot from cheribuild,
`cheribuild.py newlib-baremetal-riscv64-purecap`):

```sh
./build_tee_tests.sh                                   # writes tee_*.elf
```

Run on the Bluesim cores (inside the `prism-sim` image, see `Bluespec_simulation.md`):

```sh
# inside the prism-sim container (this directory is ~/rtl_tests, the runner is ~/rtl/)
~/rtl/run_tee_rtl_tests.sh ~/rtl_tests                       # PRISM core (SIM defaults to $SIM_PRISM)
SIM=$SIM_PICASSO ~/rtl/run_tee_rtl_tests.sh ~/rtl_tests      # negative control: no HAM CSRs, every test fails
```

Expected on the PRISM core: `SUMMARY: 29 passed, 0 failed`
and `tee_transition_cycles ... round trip = 55 cycles/iter, plain cjalr+cret call = 12 cycles/iter`
(our run: `dataset/rtl_tests/`).

The sources originate from the authors' `colored-sw-test` repository (a port of
the BESSPIN CoreMark bare-metal environment; see `LICENSE`, `LICENSE.eembc`).
