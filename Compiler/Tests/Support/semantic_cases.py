# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Check independent source snippets against their expected status and diagnostic."""

import argparse
import difflib
from pathlib import Path
import re
import subprocess
import tempfile


def fixtures():
    suite = Path(__file__).resolve().parents[1] / "Frontend/Semantic"
    return sorted(suite.glob("*-cases.test"))


def cases(fixture):
    lines = fixture.read_text(encoding="utf-8").splitlines()
    index = 0
    while index < len(lines):
        line = lines[index]
        index += 1
        if not line.strip() or line.startswith("#"):
            continue
        match = re.fullmatch(r"(EXPECT|PENDING): (OK|C[0-9]{4})( bare)?", line)
        if not match:
            raise ValueError(f"{fixture}:{index}: expected a case header")
        start = index
        while index < len(lines) and lines[index].strip():
            if lines[index].startswith(("EXPECT:", "PENDING:")):
                raise ValueError(f"{fixture}:{index + 1}: separate cases with a blank line")
            index += 1
        if start == index:
            raise ValueError(f"{fixture}:{start}: missing source")
        yield start, *match.groups(), "\n".join(lines[start:index])


def run(compiler, stdlib, path, target_args=()):
    command = [compiler, *target_args, "--stdlib", stdlib, "--src", path]
    try:
        return subprocess.run(command, capture_output=True, timeout=10)
    except subprocess.TimeoutExpired:
        return None


def check(result, path, expected):
    if result is None:
        return False, "compiler timed out"
    status_matches = result.returncode == (0 if expected == "OK" else 1)
    if status_matches and not result.stdout:
        if expected == "OK":
            if not result.stderr:
                return True, None
        elif result.stderr.startswith(f"[{expected}] Error:".encode()):
            if re.search(re.escape(path.name.encode()) + rb":[0-9]+:[0-9]+", result.stderr):
                return True, None
            return True, f"{expected} without a source filename, line and column"
    output = (result.stderr or result.stdout).decode(errors="replace").splitlines()
    return status_matches, output[0] if output else f"exit {result.returncode}"


def difference(reference, result):
    if reference is None:
        return "reference compiler timed out"
    if result is None:
        return "compiler timed out"
    if reference.returncode != result.returncode:
        return f"reference exited {reference.returncode}, compiler exited {result.returncode}"
    for stream in ("stdout", "stderr"):
        before, after = getattr(reference, stream), getattr(result, stream)
        if before != after:
            # Decode only for the failure report. Whitespace and line endings
            # are part of the comparison, including the last newline.
            diff = difflib.unified_diff(
                before.decode(errors="backslashreplace").splitlines(keepends=True),
                after.decode(errors="backslashreplace").splitlines(keepends=True),
                fromfile=f"reference {stream}", tofile=f"compiler {stream}", n=1,
            )
            return "".join(diff)
    return None


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("compiler", type=Path)
    parser.add_argument("stdlib", type=Path)
    parser.add_argument("fixtures", nargs="*", type=Path)
    parser.add_argument("--target-bits", choices=("32", "64"))
    parser.add_argument("--include-pending", action="store_true")
    parser.add_argument("--reference", type=Path, help="compare exit status and both output streams with this compiler")
    args = parser.parse_args()
    target_args = ["--target-bits", args.target_bits] if args.target_bits else []
    checked = failed = pending = correct_status = matched = identical = 0
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        path = root / "entry.co"
        for fixture in args.fixtures or fixtures():
            for line, mode, expected, bare, source in cases(fixture):
                if mode == "PENDING":
                    pending += 1
                    if not args.include_pending:
                        continue
                checked += 1
                library = root if bare else args.stdlib
                path.write_bytes(source.encode())
                result = run(args.compiler, library, path, target_args)
                status_matches, error = check(result, path, expected)
                correct_status += status_matches
                matched += error is None
                if error:
                    print(f"{fixture.name}:{line}: expected {expected}, got {error}")
                diff = None
                if args.reference:
                    # Use the same input path since the renderer prints it.
                    diff = difference(run(args.reference, library, path, target_args), result)
                    identical += diff is None
                    if diff:
                        print(f"{fixture.name}:{line}: reference mismatch\n{diff}")
                if error or diff:
                    failed += 1
    print(f"{correct_status}/{checked} matched the expected exit status")
    print(f"{matched}/{checked} also matched silent success or the expected diagnostic code with a source location")
    if args.reference:
        print(f"{identical}/{checked} matched the reference exit status and both output streams byte for byte")
    summary = f"{checked} checked, {failed} failed, {pending} pending"
    if pending:
        summary += " included" if args.include_pending else " skipped"
    print(summary)
    return int(not checked or failed > 0)


if __name__ == "__main__":
    raise SystemExit(main())
