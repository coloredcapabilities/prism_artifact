## PRISM Proofs

This repo contains the files and instructions for verifying properties of PRISM's remote attestation protocol.

### System

The original testing was completed on the following system:
- Tamarin version 1.12.0
- Maude version 3.5.1
- Ubuntu 24.04.4 LTS (noble)

### How to install

Simply clone this repo, then install both Tamarin and Maude (setup via: https://tamarin-prover.com/install.html) 

### Files

There is one main file `prism_attestation.spthy` that models the protocol and contains 5 lemmas corresponding to the desired security properties.

There is also a script `run.sh` that runs everything (i.e., proves each lemma) and produces the time and memory usage to prove each lemma.

### How to run

To run everything, simply run `run.sh`

To run a single proof, use the following command: `tamarin-prover prism_attestation.spthy --prove=<PROPERTY>` replacing `<PROPERTY>` with the lemma of interst.

There are five lemmas, corresponding to five properties, that can be put in place of `<PROPERTY>`:
- `signature_check` --> Attestation evidence that passes verification was signed by the Prover
- `tcb_code_check` --> Attestation evidence that passes verification contains a `h_tcb` that was installed and matches the expected hash
- `encl_code_check` --> Attestaion evidence that passes verification contains a `h_encl` that was installed and matches the expected hash
- `key_secrecy` --> The protocol itself does not reveal prover's secret attestation key to an adversary
- `freshness` --> Attestation evidence that passes verification uses a `color, chal` that were received by the Prover in Verifier's request.

### Example

To verify the `signature_check` lemma in isolation, run `tamarin-prover prism_attestation.spthy --prove=signature_check`

To get additional metrics (e.g., timing, memory usage), the flags `+RTS -s` can be tagged onto the end: `tamarin-prover prism_attestation.spthy --prove=signature_check`

