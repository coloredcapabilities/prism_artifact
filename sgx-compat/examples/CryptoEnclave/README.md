# CryptoEnclave

Upstream: `github.com/hmofrad/CryptoEnclave` @ `5c606157`, patched for PRISM by
[`patches/apps/CryptoEnclave.patch`](../../../patches/apps/CryptoEnclave.patch).

The PRISM experiment (E1) drives this app from
[`utils_script/run_sgx_apps.sh`](../../../utils_script/run_sgx_apps.sh), which
passes short inputs on the command line:

```sh
./crypto_app -a sha256  -intext hello_prism
./crypto_app -a aes_cbc -randomkey 16 -intext hello_prism_hello_prism
```

Upstream's own `run_all.sh` instead reads a corpus of Project Gutenberg
e-books from `gutenberg/`. That corpus is not redistributed here, so
`run_all.sh` does not run as shipped. The upstream repository's
`gutenberg/concatenate.sh` downloads the three e-books from gutenberg.org and
concatenates them into `gutenberg/out.txt`; fetch it from there if you want to
run the upstream script. No PRISM claim depends on it.
