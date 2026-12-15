# PRISM on the VCU118 FPGA (hardware-only claims)

The performance and area numbers of the paper (SPEC overhead factor, SGX
application timings, Table II, and the critical-path figures added in the
rebuttal) were measured on a Xilinx VCU118 running the two-core CHERI-Toooba
SoC of the DARPA SSITH GFE (`soc_bluespec_p3`) at 25 MHz. None of this can be
reproduced in Docker; the raw numbers are in [`dataset/`](./dataset/). This
file documents how the hardware was built so that an evaluator with a VCU118
and Vivado 2019.1 can rebuild it.

## RTL

PRISM's hardware is a patch series on the PICASSO CHERI-Toooba core:

```sh
ARTIFACT=$(pwd)                     # this repository
git clone https://github.com/coloredcapabilities/colored-toooba.git Toooba && cd Toooba
git checkout 912bd0a98eb09150b1cee72fbff15732102c09dd                   # PICASSO coloured capabilities
git -c submodule.libs/cheri-cap-lib.update=none submodule update --init --recursive
git clone https://github.com/coloredcapabilities/colored-cheri-cap-lib.git libs/cheri-cap-lib   # the fork's .gitmodules URL is private
git -C libs/cheri-cap-lib checkout 4efb9c8879838d630acab646b20996e20dcaf8e0
git apply "$ARTIFACT/patches/toooba_prism.patch"                         # PRISM: HAM, cinvoke/texit, HMM CSRs
```

The PRISM-specific modules are `src_Core/RISCY_OOO/procs/lib/TeeCam.bsv`
(the Hue-Addressed Memory, 64 NAPOT entries, one lookup port each for fetch
and data), the HAM checks in `FetchStage.bsv` and `MemExePipeline.bsv`, the
`cinvoke`/`texit` semantics in `Exec.bsv`/`Decode.bsv`/`CommitStage.bsv`, and
the HMM CSRs in `CsrFile.bsv`/`CSRs.bsvi`. The two-core configuration is
`CORE_NUM = 2` in `src_SSITH_P3/Makefile`.

Generate the Verilog for the GFE with Bluespec `bsc` (2024.01 or later; the
PICASSO artifact's Dockerfile shows the install):

```sh
cd src_SSITH_P3 && make compile_synth        # ~1 h; writes Verilog_RTL/
```

## Bitstream

Follow the GFE flow (`BESSPIN-GFE`, `soc_bluespec_p3` project) with the
generated `Verilog_RTL/` as the processor source. Synthesis plus implementation
takes 6-10 h; the design is routing-congested, so if `impl_1` fails with
`DRC RTSTAT-6` (routing incomplete) run the strategy sweep in
`colored-toooba/gfe_impl_sweep.tcl` (shipped in the PRISM Toooba tree) and use
the first run that produces a bitstream.

## Area and critical path (Table II, `dataset/fpga_timing/`)

Table II reports Vivado's placed utilization (`LUT as Logic`, `LUT as Memory`,
`CLB Registers`) for the CHERI-Toooba baseline, PICASSO and PRISM. Critical
path is the processor clock (`mmcm_clkout1`, 40 ns) period minus the worst
setup slack from the routed timing summary. With the three Vivado projects in
one directory:

```sh
cd <GFE>/vivado
utils_script/collect_critical_path.sh soc_bluespec_p3_cheri_baseline_two_cores \
                                      soc_bluespec_p3_colored_cap_artifact \
                                      soc_bluespec_p3_prism_optimised
```

Expected (our runs, `impl_1` of each; placement noise is about +/-1 ns):

| design | WNS | critical path | est. Fmax | LUT as logic | registers |
|---|---|---|---|---|---|
| CHERI-Toooba baseline | 4.64 ns | 35.4 ns | 28.3 MHz | 688,096 | 419,300 |
| PICASSO | 1.37 ns | 38.6 ns | 25.9 MHz | 717,264 | 444,820 |
| PRISM | 0.82 ns | 39.2 ns | 25.5 MHz | 769,597 | 458,542 |

The PRISM row is the RTL in `toooba_prism.patch`, which includes the HAM area
optimisations made after submission (stored NAPOT mask, single-adder EPVT
address). The Table II PRISM column (795,776 LUTs, 465,671 registers) is the
submitted RTL without them.

## HMM footprint (Sec. VI.B, `dataset/hmm_footprint.txt`)

`utils_script/hmm_footprint.sh [bbl]` reports four sizes of the firmware ELF:
the unstripped file (symbol tables included), the stripped file, the loaded
footprint (text + data + bss, what the HMM occupies in memory) and the share
of the TEE and crypto objects, plus the size of the PRISM changes to upstream
riscv-pk in lines. Our runs (`dataset/hmm_footprint.txt`):

| firmware | unstripped ELF | stripped ELF | loaded (text+data+bss) | TEE + crypto objects |
|---|---|---|---|---|
| FPGA (GFE) build, 2026-05-11 | 294.7 KB | 49.6 KB | 73.5 KB | 8.5 KB |
| QEMU build, current tree (with HACL* Ed25519/SHA-256) | 473.8 KB | 66.7 KB | 99.2 KB | 32.9 KB |

The paper's "273.7 KB" is a figure of the first kind (unstripped ELF file of
the submission-time FPGA firmware); the memory the HMM occupies at run time is
the third column. The PRISM changes are 7,529 added lines over upstream
riscv-pk, 3,760 of them imported HACL* sources (the paper's 6,286 / 4,354
count the submission-time tree).

## Software on the board

The same CheriBSD kernel and HMM firmware as in Docker, built for the GFE
target instead of QEMU: `cheribuild.py cheribsd-riscv64-purecap bbl-gfe-riscv64-purecap`
(the `-d` flag pulls dependencies). Load the bitstream with Vivado, the
firmware and kernel over JTAG with the GFE `gfe-program-fpga`/`gdb` flow, and
boot from the SD/NFS root as in the GFE documentation. The example enclaves
are transferred and run exactly as on QEMU: all `utils_script/run_*.sh`
scripts take `user@board -p 22`.

## SPEC CPU 2006 (Sec. VI.A, `dataset/spec/`)

SPEC CPU 2006 is licensed and not included. With your own SPEC ISO the
benchmarks are built with cheribuild's `spec2006` target for
`riscv64-purecap` and run on the board under PICASSO and PRISM; the overhead
factor per benchmark is cycles(PRISM)/cycles(baseline) from `hwpmc`
cycle counts. `dataset/spec/spec_overhead_factor.csv` holds the plotted
values.
