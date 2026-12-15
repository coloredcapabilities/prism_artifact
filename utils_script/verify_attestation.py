#!/usr/bin/env python3
"""Verify a PRISM attestation report on the host (E5, attestation end-to-end part).

    verify_attestation.py <attest_test.log> <measured.bin> [--bbl <bbl ELF>]

<attest_test.log> is the guest output of sgx-compat/examples/attest_test
("ATTEST key=value" lines, one block per report). <measured.bin> is the byte
stream the URTS wrote with SGX_URTS_DUMP_MEASURED while creating that enclave.
The optional BBL ELF is the firmware that ran as the HMM.

Checks (each prints one "VERIFY ... : PASS|FAIL" line):
  - the Ed25519 implementation below reproduces RFC 8032 test vector 1;
  - the HMM public key is the documented one (RFC 8032 test vector 1 key,
    see bbl/machine/tee_color.c);
  - SHA-256(measured.bin) equals the measurement in every report, so a
    verifier can recompute the measurement from the enclave file alone;
  - every report's signature verifies under the HMM public key over
    SHA-256(otype || challenge || measurement || HMM measurement)
    (little-endian 64-bit otype, the layout of tee_report_body_t);
  - a report with one bit of the challenge flipped does NOT verify;
  - with --bbl: SHA-256 of the firmware bytes [_ftext, __stop___cap_relocs) (text, rodata,
    __cap_relocs) equals the
    HMM measurement in the reports.
Exit 0 and "VERIFY: ALL PASS" if everything holds. Pure Python, no modules
beyond hashlib.
"""
import hashlib
import struct
import sys

# ---- Ed25519 verification (RFC 8032, section 6 reference code) -------------
p = 2**255 - 19
q = 2**252 + 27742317777372353535851937790883648493
d = -121665 * pow(121666, p - 2, p) % p
modp_sqrt_m1 = pow(2, (p - 1) // 4, p)


def sha512_modq(s):
    return int.from_bytes(hashlib.sha512(s).digest(), "little") % q


def point_add(P, Q):
    A = (P[1] - P[0]) * (Q[1] - Q[0]) % p
    B = (P[1] + P[0]) * (Q[1] + Q[0]) % p
    C = 2 * P[3] * Q[3] * d % p
    D = 2 * P[2] * Q[2] % p
    E, F, G, H = B - A, D - C, D + C, B + A
    return (E * F % p, G * H % p, F * G % p, E * H % p)


def point_mul(s, P):
    Q = (0, 1, 1, 0)
    while s > 0:
        if s & 1:
            Q = point_add(Q, P)
        P = point_add(P, P)
        s >>= 1
    return Q


def point_equal(P, Q):
    return (P[0] * Q[2] - Q[0] * P[2]) % p == 0 and (P[1] * Q[2] - Q[1] * P[2]) % p == 0


def recover_x(y, sign):
    if y >= p:
        return None
    x2 = (y * y - 1) * pow(d * y * y + 1, p - 2, p)
    if x2 == 0:
        return None if sign else 0
    x = pow(x2, (p + 3) // 8, p)
    if (x * x - x2) % p != 0:
        x = x * modp_sqrt_m1 % p
    if (x * x - x2) % p != 0:
        return None
    if (x & 1) != sign:
        x = p - x
    return x


g_y = 4 * pow(5, p - 2, p) % p
g_x = recover_x(g_y, 0)
G = (g_x, g_y, 1, g_x * g_y % p)


def point_decompress(s):
    if len(s) != 32:
        return None
    y = int.from_bytes(s, "little")
    sign = y >> 255
    y &= (1 << 255) - 1
    x = recover_x(y, sign)
    if x is None:
        return None
    return (x, y, 1, x * y % p)


def ed25519_verify(public, msg, signature):
    if len(public) != 32 or len(signature) != 64:
        return False
    A = point_decompress(public)
    R = point_decompress(signature[:32])
    if A is None or R is None:
        return False
    s = int.from_bytes(signature[32:], "little")
    if s >= q:
        return False
    h = sha512_modq(signature[:32] + public + msg)
    return point_equal(point_mul(s, G), point_add(R, point_mul(h, A)))


# RFC 8032 test vector 1 (also the HMM's prototype key pair)
TV1_PK = bytes.fromhex("d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a")
TV1_SIG = bytes.fromhex("e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e065224901555fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b")


# ---- report parsing -------------------------------------------------------
def parse_reports(path):
    reports, cur = [], {}
    for line in open(path, errors="replace"):
        if not line.startswith("ATTEST "):
            continue
        key, _, val = line[len("ATTEST "):].strip().partition("=")
        if key == "create_measurement":
            continue
        if key == "otype":
            if cur:
                reports.append(cur)
            cur = {"otype": int(val, 0)}
        else:
            cur[key] = bytes.fromhex(val)
    if cur:
        reports.append(cur)
    return [r for r in reports if {"chal", "measurement", "hmm_measurement", "sig", "pubkey"} <= set(r)]


def report_message(r, chal=None):
    body = struct.pack("<Q", r["otype"]) + (chal or r["chal"]) + r["measurement"] + r["hmm_measurement"]
    return hashlib.sha256(body).digest()


# ---- firmware measurement: SHA-256 of [_ftext, __stop___cap_relocs) in the ELF --
def bbl_text_hash(path):
    data = open(path, "rb").read()
    if data[:4] != b"\x7fELF" or data[4] != 2 or data[5] != 1:
        raise ValueError("not a little-endian ELF64 file")
    e_phoff, e_shoff = struct.unpack_from("<QQ", data, 0x20)
    e_phentsize, e_phnum, e_shentsize, e_shnum = struct.unpack_from("<HHHH", data, 0x36)
    sections = [struct.unpack_from("<IIQQQQIIQQ", data, e_shoff + i * e_shentsize) for i in range(e_shnum)]
    symtab = next((s for s in sections if s[1] == 2), None)  # SHT_SYMTAB
    if symtab is None:
        raise ValueError("no .symtab (stripped ELF)")
    strtab = sections[symtab[6]]
    syms = {}
    for off in range(symtab[4], symtab[4] + symtab[5], 24):
        st_name, _, _, _, st_value, _ = struct.unpack_from("<IBBHQQ", data, off)
        end = data.index(b"\0", strtab[4] + st_name)
        syms[data[strtab[4] + st_name:end].decode()] = st_value
    lo, hi = syms["_ftext"], syms["__stop___cap_relocs"]
    loads = []
    for i in range(e_phnum):
        p_type, _, p_offset, p_vaddr, _, p_filesz, p_memsz, _ = struct.unpack_from("<IIQQQQQQ", data, e_phoff + i * e_phentsize)
        if p_type == 1:  # PT_LOAD
            loads.append((p_vaddr, p_memsz, p_offset, p_filesz))
    loads.sort()
    # Walk [lo, hi): segment bytes come from the file (zero beyond p_filesz);
    # alignment gaps between segments are zero in the flat firmware image
    # (llvm-objcopy -O binary) and in memory.
    out = bytearray()
    va = lo
    while va < hi:
        seg = next((l for l in loads if l[0] <= va < l[0] + l[1]), None)
        if seg is None:
            nxt = min([l[0] for l in loads if l[0] > va] + [hi])
            out += b"\0" * (nxt - va)
            va = nxt
            continue
        p_vaddr, p_memsz, p_offset, p_filesz = seg
        n = min(hi, p_vaddr + p_memsz) - va
        rel = va - p_vaddr
        chunk = data[p_offset + rel:p_offset + min(rel + n, p_filesz)]
        out += chunk + b"\0" * (n - len(chunk))
        va += n
    return hashlib.sha256(out).digest(), hi - lo


def main():
    args = sys.argv[1:]
    bbl = None
    if "--bbl" in args:
        i = args.index("--bbl")
        bbl = args[i + 1]
        del args[i:i + 2]
    if len(args) != 2:
        print(__doc__)
        sys.exit(2)
    log, measured = args
    n_pass = n_fail = 0

    def check(what, ok, extra=""):
        nonlocal n_pass, n_fail
        print("VERIFY %s : %s%s" % (what, "PASS" if ok else "FAIL", (" (" + extra + ")") if extra else ""))
        if ok:
            n_pass += 1
        else:
            n_fail += 1

    check("Ed25519 self-test (RFC 8032 test vector 1)", ed25519_verify(TV1_PK, b"", TV1_SIG))

    reports = parse_reports(log)
    check("reports found in the guest log", len(reports) >= 1, "%d reports" % len(reports))
    if not reports:
        print("VERIFY: FAIL")
        sys.exit(1)

    pk = reports[0]["pubkey"]
    check("HMM public key is the documented key", pk == TV1_PK and all(r["pubkey"] == pk for r in reports),
          pk.hex()[:16] + "...")

    h = hashlib.sha256(open(measured, "rb").read()).digest()
    check("measurement == SHA-256 of the dumped measured bytes",
          all(r["measurement"] == h for r in reports), h.hex()[:16] + "...")

    check("Ed25519 signature verifies for every report",
          all(ed25519_verify(r["pubkey"], report_message(r), r["sig"]) for r in reports),
          "%d reports, %d enclave otypes" % (len(reports), len({r["otype"] for r in reports})))

    r = reports[0]
    flipped = bytes([r["chal"][0] ^ 1]) + r["chal"][1:]
    check("report with a flipped challenge bit does not verify",
          not ed25519_verify(r["pubkey"], report_message(r, flipped), r["sig"]))
    wrong_otype = dict(r, otype=r["otype"] ^ (1 << 15))
    check("report rebound to another otype does not verify",
          not ed25519_verify(r["pubkey"], report_message(wrong_otype), r["sig"]))

    if bbl:
        try:
            fw, n = bbl_text_hash(bbl)
            check("HMM measurement == SHA-256 of the firmware [_ftext, __stop___cap_relocs)",
                  all(x["hmm_measurement"] == fw for x in reports), "%d bytes, %s..." % (n, fw.hex()[:16]))
        except (OSError, ValueError, KeyError) as e:
            check("HMM measurement == SHA-256 of the firmware [_ftext, __stop___cap_relocs)", False, "cannot read %s: %s" % (bbl, e))
    else:
        print("VERIFY HMM measurement: skipped (no --bbl <ELF> given)")

    print("VERIFY summary: %d passed, %d failed" % (n_pass, n_fail))
    print("VERIFY: ALL PASS" if n_fail == 0 else "VERIFY: FAIL")
    sys.exit(0 if n_fail == 0 else 1)


if __name__ == "__main__":
    main()
