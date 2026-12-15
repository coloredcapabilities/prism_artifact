#!/usr/bin/env python3
"""Renumber the artifact's claims (C1, C2, ...) and experiments (E0, E1, ...).

The appendix is the source of truth:
  claims       the order of the `\\item (Cn):` lines in Major Claims -> C1, C2, ...
  experiments  the order of the `\\subsubsection{... (En)}` headings in
               Evaluation -> E0 (if the first one is the basic test), E1, ...

Every standalone "Cn"/"En" token in the appendix, the Markdown docs and the
driver scripts (utils_script/*.sh, *.py) is treated as a reference and
rewritten to its new number, so deleting or reordering a claim or experiment
in the appendix only takes running this script.

    ./renumber_claims.py            # rewrite files, print what changed
    ./renumber_claims.py --check    # change nothing; exit 1 if renumbering is needed

A reference to a claim or experiment that no longer exists in the appendix is
an error (exit 2): relabel or delete that text by hand first. When merging
experiments, give the merged parts their new number by hand; this script only
closes gaps and follows reordering.
"""
import argparse
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
APPENDIX = ROOT / "appendix" / "appendix.tex"
DOCS = [
    APPENDIX,
    *sorted(ROOT.glob("*.md")),
    *sorted(ROOT.glob("dataset/**/*.md")),
    *sorted(ROOT.glob("utils_script/**/*.md")),
    *sorted(ROOT.glob("utils_script/**/*.sh")),
    *sorted(ROOT.glob("utils_script/**/*.py")),
]

CLAIM_ITEM_RE = re.compile(r"^\s*\\item \(C(\d+)\):", re.M)
EXP_HEAD_RE = re.compile(r"^\s*\\subsubsection\{[^}]*\(E(\d+)\)\}", re.M)


def ref_re(prefix):
    return re.compile(rf"(?<![\w.]){prefix}(\d+)(?![\w.])")


def build_mapping(prefix, order, start):
    dup = sorted({n for n in order if order.count(n) > 1})
    if dup:
        sys.exit(f"duplicate {prefix} numbers in appendix: {dup}")
    return {old: new for new, old in enumerate(order, start)}


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--check", action="store_true", help="report only, do not write")
    args = ap.parse_args()

    tex = APPENDIX.read_text()
    claims = [int(n) for n in CLAIM_ITEM_RE.findall(tex)]
    exps = [int(n) for n in EXP_HEAD_RE.findall(tex)]
    if not claims or not exps:
        print(f"no claim items or experiment headings found in {APPENDIX}", file=sys.stderr)
        return 2
    mappings = {
        "C": build_mapping("C", claims, 1),
        "E": build_mapping("E", exps, 0 if exps[0] == 0 else 1),
    }

    dangling, changed, moves = [], [], []
    for prefix, mapping in mappings.items():
        moves += [f"{prefix}{o}->{prefix}{n}" for o, n in mapping.items() if o != n]
    for path in DOCS:
        text = new_text = path.read_text()
        for prefix, mapping in mappings.items():
            rx = ref_re(prefix)
            for i, line in enumerate(text.splitlines(), 1):
                for m in rx.finditer(line):
                    if int(m.group(1)) not in mapping:
                        dangling.append(f"{path.relative_to(ROOT)}:{i}: {prefix}{m.group(1)}")
            new_text = rx.sub(
                lambda m, p=prefix, mp=mapping: f"{p}{mp.get(int(m.group(1)), int(m.group(1)))}",
                new_text)
        if new_text != text:
            changed.append((path, new_text))

    if dangling:
        print("references to claims/experiments that are not in the appendix:", file=sys.stderr)
        print("\n".join("  " + d for d in dangling), file=sys.stderr)
        return 2
    if not changed:
        print("claims and experiments already numbered consecutively")
        return 0
    print(f"renumber: {', '.join(moves)}")
    for path, new_text in changed:
        print(f"  {'would update' if args.check else 'updated'} {path.relative_to(ROOT)}")
        if not args.check:
            path.write_text(new_text)
    return 1 if args.check else 0


if __name__ == "__main__":
    sys.exit(main())
