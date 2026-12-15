#!/bin/bash
# Memory footprint of the Hue Management Monitor (HMM) firmware, Sec. VI.B.
# Reports, for a built bbl ELF: the ELF file size (with symbol tables), the
# stripped file size, the loaded footprint (text + data + bss from llvm-size),
# the contribution of the TEE and HACL* objects, and the size of the PRISM
# changes relative to upstream riscv-pk in lines.
#
#   ./hmm_footprint.sh [bbl_elf] [bbl_build_dir] [bbl_src_dir]
# Defaults: the QEMU firmware built by cheribuild in this image.
set -u
. "$(dirname "$0")/env.sh" 2>/dev/null || CHERI_ROOT=${CHERI_ROOT:-$HOME/cheri}
ELF=${1:-$CHERI_ROOT/build/bbl-baremetal-riscv64-purecap-build/bbl}
BDIR=${2:-$(dirname "$ELF")}
SRC=${3:-$CHERI_ROOT/bbl}
SDK=${SDK:-$CHERI_ROOT/output/sdk/bin}
[ -f "$ELF" ] || { echo "no firmware ELF at $ELF"; exit 1; }
SIZE=$SDK/llvm-size; STRIP=$SDK/llvm-strip
kb() { awk -v b="$1" 'BEGIN{printf "%.1f KB", b/1024}'; }
echo "firmware: $ELF"
f=$(stat -c %s "$ELF"); echo "  ELF file size (with symbols)         : $(kb $f) ($f bytes)"
t=$(mktemp); cp "$ELF" "$t"; "$STRIP" "$t" 2>/dev/null; s=$(stat -c %s "$t"); rm -f "$t"
echo "  stripped ELF file size               : $(kb $s) ($s bytes)"
read -r text data bss _ < <("$SIZE" "$ELF" | awk 'NR==2{print $1, $2, $3}')
echo "  loaded footprint text+data+bss       : $(kb $((text+data+bss)))  (text $(kb $text), data $(kb $data), bss $(kb $bss))"
if ls "$BDIR"/*.o >/dev/null 2>&1; then
  tee_o=$(ls "$BDIR"/{tee_color,ed25519,sha256,sha512,Hacl_Ed25519,Hacl_SHA2_256}.o 2>/dev/null)
  if [ -n "$tee_o" ]; then
    read -r tt td tb < <("$SIZE" $tee_o | awk 'NR>1{t+=$1;d+=$2;b+=$3} END{print t, d, b}')
    echo "  of which TEE + crypto objects        : $(kb $((tt+td+tb)))  ($(echo $tee_o | xargs -n1 basename | tr '\n' ' '))"
  fi
fi
if [ -d "$SRC/.git" ]; then
  base=$(git -C "$SRC" merge-base HEAD origin/cheri_purecap 2>/dev/null || git -C "$SRC" rev-list --max-parents=0 HEAD | tail -1)
  echo "  changes vs upstream riscv-pk ($(git -C "$SRC" rev-parse --short "$base")): $(git -C "$SRC" diff --shortstat "$base" HEAD | sed 's/^ *//')"
  echo "    HACL* imports: $(git -C "$SRC" diff --shortstat "$base" HEAD -- 'machine/Hacl_*' machine/bbl_hacl_includes.h | sed 's/^ *//')"
fi
echo "Reading: the paper's Sec. VI.B figure (273.7 KB) is of the kind of the first line (unstripped"
echo "ELF file, symbol tables included); the memory the HMM occupies at run time is the text+data+bss line."
