#!/usr/bin/env python3
"""Compare MiBench cycle counts of the three Bluesim cores.

usage: compare_mibench.py baseline.csv picasso.csv prism.csv
Each csv line: "<benchmark>, <cycles>, <instructions>" (from run_mibench.sh).
Prints per-benchmark cycles, the overhead factor cycles(core)/cycles(baseline)
for PICASSO and PRISM, and the geometric mean, i.e. the Bluesim counterpart of
the paper's SPEC overhead-factor figure (Sec. VI.A).
"""
import sys, math

def load(path):
    d = {}
    for line in open(path):
        parts = [p.strip() for p in line.split(",")]
        if len(parts) >= 3 and parts[1].isdigit() and int(parts[1]) > 0:
            d[parts[0]] = (int(parts[1]), int(parts[2]))
    return d

def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    base, pic, prism = (load(p) for p in sys.argv[1:4])
    names = sorted(set(base) & set(pic) & set(prism))
    print(f"{'benchmark':<16}{'base cycles':>14}{'PICASSO cycles':>16}{'PRISM cycles':>14}{'PICASSO x':>11}{'PRISM x':>9}{'PRISM/PICASSO':>15}")
    gp, gq, gr = [], [], []
    for n in names:
        b, p, r = base[n][0], pic[n][0], prism[n][0]
        fp, fr = p / b, r / b
        gp.append(math.log(fp)); gq.append(math.log(fr)); gr.append(math.log(r / p))
        print(f"{n:<16}{b:>14,}{p:>16,}{r:>14,}{fp:>11.3f}{fr:>9.3f}{r/p:>15.3f}")
    if names:
        g = lambda xs: math.exp(sum(xs) / len(xs))
        print(f"{'geomean':<16}{'':>14}{'':>16}{'':>14}{g(gp):>11.3f}{g(gq):>9.3f}{g(gr):>15.3f}")
        missing = (set(base) | set(pic) | set(prism)) - set(names)
        if missing:
            print("not in all three runs:", ", ".join(sorted(missing)))
    else:
        print("no common benchmarks; check the csv files")

if __name__ == "__main__":
    main()
