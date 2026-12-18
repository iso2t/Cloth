# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Measure standalone executable coverage against the native Cloth driver."""

import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[2]
DRIVER = ROOT / "Tests/Compiler/Driver"
FORMATS = ("llvm-ir", "assembly", "object")


def run(args, directory, *, timeout=30, **kwargs):
    return subprocess.run(args, cwd=directory, stdin=subprocess.DEVNULL, capture_output=True, timeout=timeout, **kwargs)


def reason(result):
    return (result.stderr.decode(errors="replace").splitlines() or [f"exit {result.returncode}"])[0]


def inputs(path):
    # Reuse the driver's companion sources and deterministic clock.
    if path.parent.name == "c-interop":
        source = path.with_name("add.c") if path.stem == "main" else path.with_suffix(".c")
        if source.exists():
            return ["--c-source", source]
    if path == DRIVER / "stdlib-time.co":
        return ["--c-include", DRIVER / "Inputs/stdlib-time"]
    return []


def execute(options, directory, record):
    results = []
    for tag in ("native", "bootstrap"):
        exe = directory / f"{tag}.exe"
        link = run([options.cc, directory / f"{tag}.object", options.runtime, "-lm", "-o", exe], directory)
        if link.returncode:
            return dict(record, status=f"{tag} link failure", reason=reason(link))
        # Start the two programs with the same paths and independent files.
        work = directory / tag
        work.mkdir()
        args = []
        if record["source"] == "Inputs/stdlib-io.co":
            (work / "é.data").write_bytes(bytes.fromhex("c3a90041c080"))
            args = ["é.data", "missing"]
        elif record["source"] == "Inputs/stdlib-file-write.co":
            args = ["writé.data"]
        elif record["source"] == "Inputs/stdlib-console.co":
            args = ["parts"]
        elif record["source"] == "Inputs/stdlib-path-join.co":
            (work / "joined paths").mkdir()
            args = ["joined paths"]
        elif record["source"] in ("Inputs/stdlib-path-directory.co", "Inputs/stdlib-path-entries.co"):
            # A single file keeps enumeration output independent of filesystem order.
            folder = work / "café directory"
            folder.mkdir()
            (folder / "café.bin").touch()
            args = [folder.name]
        result = run([exe, *args], work, env=dict(os.environ, TZ="MST7", CLOTH_TEST_TIME="1704076215"))
        files = {p.relative_to(work): p.read_bytes() for p in work.rglob("*") if p.is_file()}
        results.append((result.returncode, result.stdout, result.stderr, files))
    native, bootstrap = results
    record["exit"] = [native[0], bootstrap[0]]
    record["stdout"] = native[1] == bootstrap[1]
    record["stderr"] = native[2] == bootstrap[2]
    record["files"] = native[3] == bootstrap[3]
    record["run"] = native == bootstrap and native[0] >= 0
    return record


def compare(options, path, target, triple, host):
    record = {"source": path.relative_to(DRIVER).as_posix(), "target": triple}
    common = ["--stdlib", options.stdlib, "--kind", "executable", "--src", path, *inputs(path)]
    native = [options.compiler, *common, *target]
    bootstrap = [options.bootstrap, *common, "--target", triple, *target]
    with tempfile.TemporaryDirectory(prefix="cloth-parity-") as temp:
        directory = Path(temp)
        try:
            for fmt in FORMATS:
                left = directory / f"native.{fmt}"
                right = directory / f"bootstrap.{fmt}"
                # Legalizing 65,536-bit arithmetic on i686 can take longer
                # than the ordinary limit. Give both compilers the same time.
                timeout = 120 if path == DRIVER / "stdlib-random-wide.co" and fmt != "llvm-ir" else 30
                reference = run([*native, "--emit", fmt, "-o", left], directory, timeout=timeout)
                if reference.returncode:
                    # Many driver inputs are helpers, negative cases, or
                    # require project-specific flags. Never count a crash
                    # or a missing C toolchain as a reference exclusion.
                    tool_failure = b"[C4041]" in reference.stderr and b"C signature mismatch" not in reference.stderr
                    excluded = fmt == "llvm-ir" and reference.returncode == 1 and not tool_failure
                    return dict(record, status="excluded" if excluded else "reference failure", reason=reason(reference))
                actual = run([*bootstrap, "--emit", fmt, "-o", right], directory, timeout=timeout)
                if actual.returncode:
                    if actual.returncode != 1:
                        return dict(record, status="compiler failure", reason=reason(actual))
                    if fmt == "llvm-ir":
                        check = run([*bootstrap, "--check"], directory)
                        if check.returncode:
                            status = "check rejected" if check.returncode == 1 else "compiler failure"
                            return dict(record, status=status, reason=reason(check))
                    return dict(record, status=f"{fmt} rejected", reason=reason(actual))
                record[fmt] = left.read_bytes() == right.read_bytes()
            record["status"] = "emitted"
            if options.runtime and triple == host:
                return execute(options, directory, record)
            return record
        except (OSError, subprocess.TimeoutExpired) as error:
            return dict(record, status="test failure", reason=str(error))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compiler", required=True, help="C++ compiler executable")
    parser.add_argument("--bootstrap", required=True, type=Path)
    parser.add_argument("--stdlib", type=Path, default=ROOT / "Stdlib/StandardLibrary/src")
    parser.add_argument("--target-bits", choices=("32", "64"), action="append", help="repeat to test both widths")
    parser.add_argument("--runtime", type=Path, help="link and run host programs using this runtime archive")
    parser.add_argument("--cc", default="cc")
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--json", type=Path, help="save per-file results and first diagnostics")
    parser.add_argument("--strict", action="store_true", help="also fail on unsupported inputs or byte differences")
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    for key in ("compiler", "bootstrap", "stdlib", "runtime", "cc"):
        value = getattr(args, key)
        if value and Path(value).exists():
            setattr(args, key, Path(value).resolve())
    if os.name != "nt":
        import resource

        resource.setrlimit(resource.RLIMIT_CORE, (0, 0))

    host = subprocess.check_output([args.compiler, "--print-target"], text=True).strip()
    sources = sorted(DRIVER.rglob("*.co"))
    records = []
    failed = False
    for bits in args.target_bits or [None]:
        target = ["--target-bits", bits] if bits else []
        triple = subprocess.check_output([args.compiler, "--print-target", *target], text=True).strip()
        with ThreadPoolExecutor(max_workers=args.jobs) as pool:
            rows = list(pool.map(lambda path: compare(args, path, target, triple, host), sources))
        records.extend(rows)
        counts = Counter(r["status"] for r in rows)
        eligible = len(rows) - counts["excluded"]
        exact = sum(all(r.get(fmt) for fmt in FORMATS) for r in rows)
        runs = [r for r in rows if "run" in r]
        print(f"{triple}   {eligible} reference programs   {counts['emitted']} emitted   {exact} byte-identical")
        print("  " + ", ".join(f"{n} {status}" for status, n in sorted(counts.items())))
        print("  " + ", ".join(f"{sum(bool(r.get(fmt)) for r in rows)} matching {fmt}" for fmt in FORMATS))
        if runs:
            print(f"  {sum(r['run'] for r in runs)}/{len(runs)} matching runs")
        for row in rows:
            if row.get("run") is False or row["status"].endswith("failure"):
                print(f"  {row['source']}   {row.get('reason', 'runtime mismatch')}")
                failed = True
        if not counts["emitted"] or (args.strict and exact != eligible):
            failed = True
    if args.runtime and not any("run" in r for r in records):
        print("No host programs ran. Check --target-bits and --runtime.")
        failed = True
    if args.json:
        args.json.write_text(json.dumps(records, indent=2) + "\n", encoding="utf-8")
    return int(failed)


if __name__ == "__main__":
    raise SystemExit(main())
