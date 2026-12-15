# Bare-metal HAM / cinvoke / texit tests on the RTL (E6, C7)

Output of `utils_script/rtl_tests/run_tee_rtl_tests.sh` inside the `prism-sim`
image (Bluesim, cycle-accurate simulation of the CHERI-Toooba RTL in
`patches/toooba_prism.patch`), on the 29 programs of `rtl_tests/`.

| file | content |
|---|---|
| `prism_core.txt` | PRISM core: 29 PASS; `tee_transition_cycles`: cinvoke+texit round trip 55 cycles/iteration vs 12 for a plain `cjalr`+`cret` call; `tee_ham_active_cost*`: loop cycles with and without an active hue (see `Bluespec_simulation.md`) |
| `picasso_core.txt` | negative control on the PICASSO core (no HAM CSRs): every HAM program traps at its first `csrw` to a HAM CSR; only `tee_ham_active_cost_cc` (no HAM) passes |
| `logs/<test>.tail.txt` | last `tohost`, commit-trap and HAM lines of each PRISM-core simulation log |

Bluesim is deterministic: a rerun must reproduce every line, including the two
cycle counts.
