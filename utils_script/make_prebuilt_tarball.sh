#!/bin/bash
# Recreate prism-prebuilt.tar.zst (the input of Dockerfile.prebuilt) from an
# image built from source with ./Dockerfile.
#
#   ./utils_script/make_prebuilt_tarball.sh [image] [outdir]
#       image:  from-source image (default: prism)
#       outdir: where the tarball and its .sha256 go (default: .)
#
# Steps (run in a throwaway container, the image itself is not modified):
#   1. drop what no experiment uses from the guest rootfs: debug symbols
#      (usr/lib/debug, boot/kernel/kernel.full), the base-system test suite
#      (usr/tests) and the second kernel config (boot/kernel.CHERI-QEMU), also
#      from the METALOG manifests, and rebuild the disk image with cheribuild;
#   2. pack the CHERI SDK (without CHERI-QEMU, which Dockerfile.prebuilt builds
#      from source, LLVM developer tools, static LLVM libraries and debug
#      files), the disk image, the kernel QEMU boots, the ccc compiler wrapper,
#      the guest ssh key and the Toooba tree with the three Bluesim cores
#      (without build_dir);
#   3. compress with zstd -19 and print the SHA-256 for Dockerfile.prebuilt.
# Takes ~10 min; needs ~5 GB in outdir's filesystem.
set -euo pipefail

IMAGE=${1:-prism}
OUT=$(cd "${2:-.}" && pwd)
NAME=prism-prebuilt.tar.zst
CT=prism-make-prebuilt-$$
command -v zstd >/dev/null || { echo "zstd not found (apt install zstd)"; exit 1; }

docker run -d --name "$CT" "$IMAGE" sleep infinity >/dev/null
trap 'docker rm -f "$CT" >/dev/null 2>&1 || true' EXIT

echo "== pruning the guest rootfs and rebuilding the disk image"
docker exec "$CT" bash -c '
set -euo pipefail
cd ~/cheri/output/rootfs-riscv64-purecap
rm -rf usr/lib/debug usr/tests boot/kernel.CHERI-QEMU boot/kernel/kernel.full
for m in METALOG.world METALOG.kernel; do
  grep -vE "^\./(usr/lib/debug|usr/tests|boot/kernel\.CHERI-QEMU)(/| |$)|^\./boot/kernel/kernel\.full " $m > /tmp/$m
  cp /tmp/$m $m
done
cd ~/cheri/cheribuild && ./cheribuild.py disk-image-riscv64-purecap --skip-update >/tmp/disk-image.log 2>&1 ||
  { tail -20 /tmp/disk-image.log; exit 1; }'

echo "== packing"
EX=()
for b in clang-scan-deps clang-repl bugpoint clang-linker-wrapper llvm-lto llvm-lto2 llvm-c-test \
         llvm-reduce llvm-dwarfutil dsymutil llvm-dwp llvm-gsymutil lli c-index-test clang-refactor \
         clang-rename llvm-jitlink llvm-cfi-verify llvm-profgen sancov llvm-libtool-darwin llvm-ml \
         llvm-rtdyld llvm-pdbutil llvm-xray diagtool obj2yaml yaml2obj llvm-extract opt llc \
         llvm-exegesis llvm-opt-fuzzer llvm-isel-fuzzer llvm-split llvm-link llvm-dis llvm-as \
         llvm-bcanalyzer llvm-diff llvm-cat llvm-modextract llvm-tli-checker llvm-debuginfod-find \
         llvm-ifs llvm-mca llvm-cov llvm-profdata llvm-sim llvm-tapi-diff llvm-remark-size-diff \
         llvm-stress llvm-undname llvm-dlltool llvm-lib llvm-rc llvm-windres llvm-mt llvm-cvtres; do
  EX+=("--exclude=cheri/output/sdk/bin/$b")
done
SIMDIR=cheri/Toooba/builds/RV64ACDFIMSUxCHERI_Toooba_bluesim
docker exec "$CT" tar -C /home/ubuntu --sparse -cf - "${EX[@]}" \
    '--exclude=cheri/output/sdk/bin/qemu-*' --exclude=cheri/output/sdk/share/qemu \
    --exclude=cheri/output/sdk/libexec/qemu-bridge-helper \
    '--exclude=cheri/output/sdk/lib/lib*.a' '--exclude=cheri/output/sdk/bbl*' \
    --exclude=cheri/output/sdk/sysroot-riscv64-purecap/usr/lib/debug \
    cheri/output/sdk cheri/output/cheribsd-riscv64-purecap.img \
    cheri/output/rootfs-riscv64-purecap/boot/kernel \
    cheri/cheribsd/tests_programs/ccc cheri/extra-files .ssh/id_ed25519 .ssh/id_ed25519.pub \
    --exclude=$SIMDIR/build_dir --exclude=$SIMDIR/exe_HW_sim --exclude=$SIMDIR/exe_HW_sim.so \
    cheri/Toooba | zstd -T0 -19 -q -f -o "$OUT/$NAME"

( cd "$OUT" && sha256sum "$NAME" | tee "$NAME.sha256" )
echo "== $OUT/$NAME ($(du -h "$OUT/$NAME" | cut -f1)); put the hash into PREBUILT_SHA256 in Dockerfile.prebuilt"
