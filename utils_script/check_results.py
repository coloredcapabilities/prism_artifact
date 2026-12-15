#!/usr/bin/env python3
"""
Validate PRISM artifact experiment results against the reference dataset.

Usage:
    check_results.py <results_dir> [--dataset <dir>]

Compares produced logs in results_dir against reference data in dataset/ and
reports MATCH/MISMATCH/MISSING for each experiment. Exits 0 if all present
experiments match, 1 otherwise.
"""

import sys
import os
import re
from pathlib import Path


def normalize_line(line):
    """Strip \r and trailing whitespace."""
    return line.rstrip('\r\n \t')


def read_lines(path):
    """Read file and normalize lines, tolerating missing files."""
    try:
        with open(path, 'r', encoding='utf-8', errors='replace') as f:
            return [normalize_line(line) for line in f]
    except FileNotFoundError:
        return None


def check_basic_test(results_dir, dataset_dir):
    """
    E0: Basic test (faulttest)
    Reference: dataset/faulttest_expected_output.txt
    Check: "=== ALL PASS ===" present and same number of PASS lines.
    Example: "    PASS" (7 times in reference)
    """
    result_file = results_dir / 'basic_test.log'
    ref_file = dataset_dir / 'faulttest_expected_output.txt'

    result_lines = read_lines(result_file)
    ref_lines = read_lines(ref_file)

    if result_lines is None:
        return 'MISSING', 'basic_test.log not found'
    if ref_lines is None:
        return 'ERROR', 'reference file missing'

    # Check for "=== ALL PASS ==="
    if not any('=== ALL PASS ===' in line for line in result_lines):
        return 'MISMATCH', 'missing "=== ALL PASS ==="'

    # Count PASS lines (lines starting with whitespace + PASS, excluding === ALL PASS ===)
    result_pass = sum(1 for line in result_lines if re.match(r'^\s+PASS', line) and '===' not in line)
    ref_pass = sum(1 for line in ref_lines if re.match(r'^\s+PASS', line) and '===' not in line)

    if result_pass != ref_pass:
        return 'MISMATCH', f'{result_pass} PASS lines, expected {ref_pass}'

    return 'MATCH', f'{result_pass} PASS lines, === ALL PASS ==='


def check_isolation_test(results_dir, dataset_dir):
    """
    E4: Isolation test (isolation negative tests part)
    Reference: dataset/isolation_test/isolation_test_qemu.txt
    Check: "=== ALL PASS ===" present.
    """
    result_file = results_dir / 'isolation_test.log'
    ref_file = dataset_dir / 'isolation_test' / 'isolation_test_qemu.txt'

    result_lines = read_lines(result_file)
    ref_lines = read_lines(ref_file)

    if result_lines is None:
        return 'MISSING', 'isolation_test.log not found'
    if ref_lines is None:
        return 'ERROR', 'reference file missing'

    if not any('=== ALL PASS ===' in line for line in result_lines):
        return 'MISMATCH', 'missing "=== ALL PASS ==="'

    return 'MATCH', '=== ALL PASS ==='


def check_stress_test(results_dir, dataset_dir):
    """
    E4: Stress test (interrupt-resume stress part)
    Reference: dataset/stress_test/stress_test_qemu.txt (for the format only;
    counters depend on run length and timer rate).
    Check: "=== ALL PASS ===", failures=0, intr_resumes > 0.
    """
    result_file = results_dir / 'stress_test.log'
    result_lines = read_lines(result_file)
    if result_lines is None:
        return 'MISSING', 'stress_test.log not found'
    if not any('=== ALL PASS ===' in line for line in result_lines):
        return 'MISMATCH', 'missing "=== ALL PASS ==="'
    counters = {}
    for line in result_lines:
        m = re.match(r'^(rounds|ecalls|ocalls|intr_resumes|failures)=(\d+)\s*$', line)
        if m:
            counters[m.group(1)] = int(m.group(2))
    for key in ('rounds', 'ecalls', 'ocalls', 'intr_resumes', 'failures'):
        if key not in counters:
            return 'MISMATCH', f'summary line "{key}=N" missing'
    if counters['failures'] != 0:
        return 'MISMATCH', f"failures={counters['failures']}"
    if counters['intr_resumes'] == 0:
        return 'MISMATCH', 'intr_resumes=0 (asynchronous exit path not exercised)'
    return 'MATCH', (f"{counters['ecalls']} ecalls, {counters['ocalls']} ocalls, "
                     f"{counters['intr_resumes']} interrupt resumes, 0 failures")


def check_abuse_test(results_dir, dataset_dir):
    """
    E4: HMM/kernel abuse test (malformed HMM inputs part)
    Reference: dataset/abuse_test/abuse_test_qemu.txt
    Check: "=== ALL PASS ===" and the same number of ": PASS" case lines.
    """
    result_file = results_dir / 'abuse_test.log'
    ref_file = dataset_dir / 'abuse_test' / 'abuse_test_qemu.txt'
    result_lines = read_lines(result_file)
    ref_lines = read_lines(ref_file)
    if result_lines is None:
        return 'MISSING', 'abuse_test.log not found'
    if ref_lines is None:
        return 'ERROR', 'reference file missing'
    if not any('=== ALL PASS ===' in line for line in result_lines):
        return 'MISMATCH', 'missing "=== ALL PASS ==="'
    result_pass = sum(1 for line in result_lines if re.search(r': PASS\s*$', line))
    ref_pass = sum(1 for line in ref_lines if re.search(r': PASS\s*$', line))
    if result_pass != ref_pass:
        return 'MISMATCH', f'{result_pass} cases passed, expected {ref_pass}'
    return 'MATCH', f'{result_pass} abuse cases rejected cleanly, === ALL PASS ==='


def check_attest_test(results_dir, dataset_dir):
    """
    E5: remote attestation end to end (attestation end-to-end part; attest_test + verify_attestation.py)
    Reference: dataset/attest_test/attest_test_qemu.txt
    Check: "=== ALL PASS ===" (guest checks), "VERIFY: ALL PASS" (host-side
    verification) and the same number of ": PASS" lines as the reference.
    """
    result_file = results_dir / 'attest_test.log'
    ref_file = dataset_dir / 'attest_test' / 'attest_test_qemu.txt'
    result_lines = read_lines(result_file)
    ref_lines = read_lines(ref_file)
    if result_lines is None:
        return 'MISSING', 'attest_test.log not found'
    if ref_lines is None:
        return 'ERROR', 'reference file missing'
    if not any('=== ALL PASS ===' in line for line in result_lines):
        return 'MISMATCH', 'missing "=== ALL PASS ===" (guest-side checks)'
    if not any('VERIFY: ALL PASS' in line for line in result_lines):
        return 'MISMATCH', 'missing "VERIFY: ALL PASS" (host-side verification)'
    pass_re = re.compile(r': PASS(\s*$| \()')
    result_pass = sum(1 for line in result_lines if pass_re.search(line))
    ref_pass = sum(1 for line in ref_lines if pass_re.search(line))
    if result_pass != ref_pass:
        return 'MISMATCH', f'{result_pass} checks passed, expected {ref_pass}'
    n_guest = sum(1 for line in result_lines if pass_re.search(line) and not line.startswith('VERIFY'))
    return 'MATCH', f'{n_guest} guest checks + {result_pass - n_guest} host verifications, signature verifies'


def check_regleak_test(results_dir, dataset_dir):
    """
    E4: register-file confidentiality on every exit path (register-file confidentiality part)
    Reference: dataset/regleak_test/regleak_test_qemu.txt
    Check: "=== ALL PASS ===", no "LEAK" line, same number of ": PASS" lines.
    """
    result_file = results_dir / 'regleak_test.log'
    ref_file = dataset_dir / 'regleak_test' / 'regleak_test_qemu.txt'
    result_lines = read_lines(result_file)
    ref_lines = read_lines(ref_file)
    if result_lines is None:
        return 'MISSING', 'regleak_test.log not found'
    if ref_lines is None:
        return 'ERROR', 'reference file missing'
    if not any('=== ALL PASS ===' in line for line in result_lines):
        return 'MISMATCH', 'missing "=== ALL PASS ==="'
    leaks = sum(1 for line in result_lines if 'LEAK' in line)
    if leaks:
        return 'MISMATCH', f'{leaks} register leak lines'
    pass_re = re.compile(r': PASS(\s*$| \()')
    result_pass = sum(1 for line in result_lines if pass_re.search(line))
    ref_pass = sum(1 for line in ref_lines if pass_re.search(line))
    if result_pass != ref_pass:
        return 'MISMATCH', f'{result_pass} checks passed, expected {ref_pass}'
    return 'MATCH', f'{result_pass} exit paths, 0 register leaks, === ALL PASS ==='


def check_sgx_apps(results_dir, dataset_dir):
    """
    E1: SGX applications (crypto_sha256, crypto_aescbc, kmeans_100k_k2, sqlite_select1)
    Reference: dataset/sgx_apps/qemu_pvt_reports.txt
    Check: [pvt] REPORT counters (peak_live, total_alloc, total_free, etc.)
    Example: "crypto_sha256    [pvt] REPORT peak_live=1 live_now=1 untracked=0 total_alloc=2 total_free=1 swept_caps=0 slots=32767 sweeps=0"
    Do NOT compare timing lines (which contain comma-separated floats).
    """
    apps = ['crypto_sha256', 'crypto_aescbc', 'kmeans_100k_k2', 'sqlite_select1']
    ref_file = dataset_dir / 'sgx_apps' / 'qemu_pvt_reports.txt'
    ref_lines = read_lines(ref_file)

    if ref_lines is None:
        return 'ERROR', 'reference file missing'

    # Parse reference reports
    ref_reports = {}
    for line in ref_lines:
        match = re.search(r'(\S+)\s+\[pvt\] REPORT (.+)', line)
        if match:
            app_name = match.group(1)
            report_str = match.group(2)
            # Parse key=value pairs
            report = {}
            for kv in re.findall(r'(\w+)=(\d+)', report_str):
                report[kv[0]] = int(kv[1])
            ref_reports[app_name] = report

    # Check each app
    mismatches = []
    missing = []
    for app in apps:
        result_file = results_dir / f'{app}.log'
        result_lines = read_lines(result_file)

        if result_lines is None:
            missing.append(app)
            continue

        # Find the LAST [pvt] REPORT line: the enclave prints one per ECALL
        # (SQLite: one per statement), and run_sgx_apps.sh reports the last one.
        result_report = None
        for line in result_lines:
            match = re.search(r'\[pvt\] REPORT (.+)', line)
            if match:
                report_str = match.group(1)
                result_report = {}
                for kv in re.findall(r'(\w+)=(\d+)', report_str):
                    result_report[kv[0]] = int(kv[1])

        if result_report is None:
            mismatches.append(f'{app}: no [pvt] REPORT found')
            continue

        # Compare key counters (not live_now, which varies)
        ref = ref_reports.get(app, {})
        for key in ['peak_live', 'total_alloc', 'total_free', 'untracked']:
            if key in ref and result_report.get(key) != ref[key]:
                mismatches.append(f'{app}: {key}={result_report.get(key)}, expected {ref[key]}')

    if missing and not mismatches:
        return 'MISSING', ', '.join(missing)
    if mismatches:
        return 'MISMATCH', '; '.join(mismatches)

    return 'MATCH', f'{len(apps)} apps, [pvt] REPORT counters match'


def check_pvt_test(results_dir, dataset_dir):
    """
    E3: PVT temporal safety test (temporal-safety stress part)
    Reference: dataset/pvt_test/pvt_test_default_slots.log and pvt_test_64_slots.log
    Check: "REVOCATION+REUSE OK" in both, "SWEEP REVOKED STALE CAP OK" in 64-slot run.
    """
    checks = [
        ('pvt_test_default.log', 'REVOCATION+REUSE OK', False),
        ('pvt_test_64.log', 'REVOCATION+REUSE OK', False),
        ('pvt_test_64.log', 'SWEEP REVOKED STALE CAP OK', False),
    ]

    missing = []
    failed = []

    for filename, pattern, _ in checks:
        result_file = results_dir / filename
        result_lines = read_lines(result_file)

        if result_lines is None:
            missing.append(filename)
            continue

        if not any(pattern in line for line in result_lines):
            failed.append(f'{filename}: missing "{pattern}"')

    if missing:
        return 'MISSING', ', '.join(missing)
    if failed:
        return 'MISMATCH', '; '.join(failed)

    return 'MATCH', 'REVOCATION+REUSE OK (both), SWEEP REVOKED STALE CAP OK (64)'


def check_juliet(results_dir, dataset_dir):
    """
    E3: Juliet use-after-free detection (Juliet UAF part)
    Reference: dataset/juliet/detection_matrix.txt
    Check: CWE-416 detected/benign counts (392/392 and 392/392).
    Example matrix:
        bad (vulnerable)             detected   total
        CWE-416 use-after-free       392        392

        good (benign)                clean      total
        CWE-416                      392        392
    """
    result_file = results_dir / 'juliet.log'
    ref_file = dataset_dir / 'juliet' / 'detection_matrix.txt'

    result_lines = read_lines(result_file)
    ref_lines = read_lines(ref_file)

    if result_lines is None:
        return 'MISSING', 'juliet.log not found'
    if ref_lines is None:
        return 'ERROR', 'reference file missing'

    def parse_matrix(lines):
        """Parse the detection matrix and extract CWE-416 counts."""
        counts = {}
        in_bad = False
        in_good = False
        for line in lines:
            if 'bad (vulnerable)' in line:
                in_bad = True
                in_good = False
            elif 'good (benign)' in line:
                in_bad = False
                in_good = True
            elif 'TOTAL' in line:
                in_bad = in_good = False
            elif 'CWE-416' in line:
                parts = line.split()
                # Find the two numbers
                nums = [p for p in parts if p.isdigit()]
                if len(nums) >= 2:
                    if in_bad:
                        counts['bad_detected'] = int(nums[0])
                        counts['bad_total'] = int(nums[1])
                    elif in_good:
                        counts['good_clean'] = int(nums[0])
                        counts['good_total'] = int(nums[1])
        return counts

    result_counts = parse_matrix(result_lines)
    ref_counts = parse_matrix(ref_lines)

    mismatches = []
    for key in ['bad_detected', 'bad_total', 'good_clean', 'good_total']:
        if result_counts.get(key) != ref_counts.get(key):
            mismatches.append(f'{key}={result_counts.get(key)}, expected {ref_counts.get(key)}')

    if mismatches:
        return 'MISMATCH', '; '.join(mismatches)

    return 'MATCH', f'CWE-416 detected={ref_counts["bad_detected"]}/{ref_counts["bad_total"]}, benign={ref_counts["good_clean"]}/{ref_counts["good_total"]}'


def check_sqlite_slt(results_dir, dataset_dir):
    """
    E2: SQLite sqllogictest suite
    Reference: dataset/sqlite_pvt/slt_summary.txt
    Check: per-test status, peak_live, total_alloc, sweeps (deterministic counters).
    Columns are matched by header name (the reference has an extra wall_s column).
    Do NOT compare exec_s (timing) or wall_s.
    """
    result_file = results_dir / 'sqlite_slt_summary.txt'
    ref_file = dataset_dir / 'sqlite_pvt' / 'slt_summary.txt'

    result_lines = read_lines(result_file)
    ref_lines = read_lines(ref_file)

    if result_lines is None:
        return 'MISSING', 'sqlite_slt_summary.txt not found'
    if ref_lines is None:
        return 'ERROR', 'reference file missing'

    def parse_summary(lines):
        """Parse the summary table by its header row, so that an extra column
        (the reference file has wall_s, the scripts' output does not) is harmless.
        Header: "test status statements [wall_s] peak_live total_alloc sweeps swept_caps exec_s"
        Row:    "select1    PASS     1031       81        230         58297       1      184       73.73"
        """
        tests = {}
        cols = None
        for line in lines:
            parts = line.split()
            if not parts:
                continue
            if parts[0] == 'test':
                cols = {name: i for i, name in enumerate(parts)}
                continue
            if cols is None or len(parts) < len(cols) - 1:
                continue
            row = {name: (parts[i] if i < len(parts) else None) for name, i in cols.items()}
            tests[parts[0]] = row
        return tests
    result_tests = parse_summary(result_lines)
    ref_tests = parse_summary(ref_lines)

    # Only compare tests that exist in result (allows --quick mode with subset)
    mismatches = []
    for test_name, result in result_tests.items():
        if test_name not in ref_tests:
            continue
        ref = ref_tests[test_name]

        for key in ['status', 'statements', 'peak_live', 'total_alloc', 'sweeps']:
            if result.get(key) != ref.get(key):
                mismatches.append(f'{test_name}.{key}={result.get(key)}, expected {ref.get(key)}')

    if mismatches:
        return 'MISMATCH', '; '.join(mismatches)

    test_list = ', '.join(sorted(result_tests.keys()))
    return 'MATCH', f'{len(result_tests)} tests ({test_list}), deterministic counters match'


def check_lifecycle_test(results_dir, dataset_dir):
    """
    E4: process lifecycle and fd misuse (process lifecycle part)
    Reference: dataset/lifecycle_test/lifecycle_test_qemu.txt
    Check: "=== ALL PASS ===" and the same number of ": PASS" lines as reference.
    """
    result_file = results_dir / 'lifecycle_test.log'
    ref_file = dataset_dir / 'lifecycle_test' / 'lifecycle_test_qemu.txt'
    result_lines = read_lines(result_file)
    ref_lines = read_lines(ref_file)
    if result_lines is None:
        return 'MISSING', 'lifecycle_test.log not found'
    if ref_lines is None:
        return 'ERROR', 'reference file missing'
    if not any('=== ALL PASS ===' in line for line in result_lines):
        return 'MISMATCH', 'missing "=== ALL PASS ==="'
    pass_re = re.compile(r': PASS(\s*$| \()')
    result_pass = sum(1 for line in result_lines if pass_re.search(line))
    ref_pass = sum(1 for line in ref_lines if pass_re.search(line))
    if result_pass != ref_pass:
        return 'MISMATCH', f'{result_pass} checks passed, expected {ref_pass}'
    return 'MATCH', f'{result_pass} lifecycle checks, === ALL PASS ==='


def check_churn_test(results_dir, dataset_dir):
    """
    E4: lifecycle churn and attestation under load (lifecycle churn part; churn_test + verify_attestation.py)
    Reference: dataset/churn_test/churn_test_qemu.txt
    Check: "=== ALL PASS ===" (guest), "VERIFY: ALL PASS" (host) and same ": PASS" count.
    """
    result_file = results_dir / 'churn_test.log'
    ref_file = dataset_dir / 'churn_test' / 'churn_test_qemu.txt'
    result_lines = read_lines(result_file)
    ref_lines = read_lines(ref_file)
    if result_lines is None:
        return 'MISSING', 'churn_test.log not found'
    if ref_lines is None:
        return 'ERROR', 'reference file missing'
    if not any('=== ALL PASS ===' in line for line in result_lines):
        return 'MISMATCH', 'missing "=== ALL PASS ===" (guest-side checks)'
    if not any('VERIFY: ALL PASS' in line for line in result_lines):
        return 'MISMATCH', 'missing "VERIFY: ALL PASS" (host-side verification)'
    pass_re = re.compile(r': PASS(\s*$| \()')
    result_pass = sum(1 for line in result_lines if pass_re.search(line))
    ref_pass = sum(1 for line in ref_lines if pass_re.search(line))
    if result_pass != ref_pass:
        return 'MISMATCH', f'{result_pass} checks passed, expected {ref_pass}'
    n_guest = sum(1 for line in result_lines if pass_re.search(line) and not line.startswith('VERIFY'))
    return 'MATCH', f'{n_guest} guest checks + {result_pass - n_guest} host verifications, signatures verified'


def check_host_abuse_test(results_dir, dataset_dir):
    """
    E4: hostile host: raw entry and ioctl fuzz (hostile host part)
    Reference: dataset/host_abuse_test/host_abuse_test_qemu.txt
    Check: "=== ALL PASS ===" and the same number of ": PASS" lines as reference.
    """
    result_file = results_dir / 'host_abuse_test.log'
    ref_file = dataset_dir / 'host_abuse_test' / 'host_abuse_test_qemu.txt'
    result_lines = read_lines(result_file)
    ref_lines = read_lines(ref_file)
    if result_lines is None:
        return 'MISSING', 'host_abuse_test.log not found'
    if ref_lines is None:
        return 'ERROR', 'reference file missing'
    if not any('=== ALL PASS ===' in line for line in result_lines):
        return 'MISMATCH', 'missing "=== ALL PASS ==="'
    pass_re = re.compile(r': PASS(\s*$| \()')
    result_pass = sum(1 for line in result_lines if pass_re.search(line))
    ref_pass = sum(1 for line in ref_lines if pass_re.search(line))
    if result_pass != ref_pass:
        return 'MISMATCH', f'{result_pass} checks passed, expected {ref_pass}'
    return 'MATCH', f'{result_pass} hostile-host checks, === ALL PASS ==='


def check_pvt_fuzz_test(results_dir, dataset_dir):
    """
    E3: in-enclave allocator fuzz (allocator fuzz part)
    Reference: dataset/pvt_fuzz_test/pvt_fuzz_test_qemu.txt
    Check: "=== ALL PASS ===" and the same number of ": PASS" lines as reference.
    """
    result_file = results_dir / 'pvt_fuzz_test.log'
    ref_file = dataset_dir / 'pvt_fuzz_test' / 'pvt_fuzz_test_qemu.txt'
    result_lines = read_lines(result_file)
    ref_lines = read_lines(ref_file)
    if result_lines is None:
        return 'MISSING', 'pvt_fuzz_test.log not found'
    if ref_lines is None:
        return 'ERROR', 'reference file missing'
    if not any('=== ALL PASS ===' in line for line in result_lines):
        return 'MISMATCH', 'missing "=== ALL PASS ==="'
    pass_re = re.compile(r': PASS(\s*$| \()')
    result_pass = sum(1 for line in result_lines if pass_re.search(line))
    ref_pass = sum(1 for line in ref_lines if pass_re.search(line))
    if result_pass != ref_pass:
        return 'MISMATCH', f'{result_pass} checks passed, expected {ref_pass}'
    return 'MATCH', f'{result_pass} allocator fuzz checks, === ALL PASS ==='


def main():
    if len(sys.argv) < 2 or sys.argv[1] in ('-h', '--help'):
        print(__doc__)
        sys.exit(0)

    results_dir = Path(sys.argv[1])

    # Find dataset directory
    dataset_dir = None
    if '--dataset' in sys.argv:
        idx = sys.argv.index('--dataset')
        if idx + 1 < len(sys.argv):
            dataset_dir = Path(sys.argv[idx + 1])

    if dataset_dir is None:
        # Default: <repo>/dataset relative to this script
        script_dir = Path(__file__).parent
        dataset_dir = script_dir.parent / 'dataset'

    if not dataset_dir.is_dir():
        print(f'ERROR: dataset directory not found: {dataset_dir}', file=sys.stderr)
        sys.exit(1)

    print(f'Validating results in {results_dir}')
    print(f'against reference dataset in {dataset_dir}')
    print()

    experiments = [
        ('E0', 'basic test', check_basic_test),
        ('E4', 'isolation test', check_isolation_test),
        ('E5', 'stress test', check_stress_test),
        ('E4', 'abuse test', check_abuse_test),
        ('E6', 'attestation', check_attest_test),
        ('E4', 'lifecycle test', check_lifecycle_test),
        ('E5', 'churn test', check_churn_test),
        ('E4', 'host abuse', check_host_abuse_test),
        ('E3', 'pvt fuzz', check_pvt_fuzz_test),
        ('E4', 'register leak', check_regleak_test),
        ('E1', 'SGX apps', check_sgx_apps),
        ('E3', 'pvt test', check_pvt_test),
        ('E3', 'Juliet', check_juliet),
        ('E2', 'SQLite SLT', check_sqlite_slt),
    ]

    all_pass = True
    for exp_id, exp_name, check_fn in experiments:
        status, detail = check_fn(results_dir, dataset_dir)
        status_sym = '✓' if status == 'MATCH' else '✗'
        print(f'{exp_id:3s} {exp_name:16s} {status:8s} {detail}')
        if status != 'MATCH':
            all_pass = False

    print()
    if all_pass:
        print('All experiments MATCH the reference dataset.')
        sys.exit(0)
    else:
        print('Some experiments MISMATCH or are MISSING.')
        sys.exit(1)


if __name__ == '__main__':
    main()
