# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Check independent source snippets against their expected status and diagnostic."""

import argparse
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


def check(compiler, stdlib, path, source, expected):
    path.write_bytes(source.encode())
    try:
        result = subprocess.run([compiler, "--stdlib", stdlib, "--src", path], capture_output=True, timeout=10)
    except subprocess.TimeoutExpired:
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


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("compiler", type=Path)
    parser.add_argument("stdlib", type=Path)
    parser.add_argument("fixtures", nargs="*", type=Path)
    parser.add_argument("--include-pending", action="store_true")
    args = parser.parse_args()
    checked = failed = pending = correct_status = 0
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        for fixture in args.fixtures or fixtures():
            for line, mode, expected, bare, source in cases(fixture):
                if mode == "PENDING":
                    pending += 1
                    if not args.include_pending:
                        continue
                checked += 1
                library = root if bare else args.stdlib
                status_matches, error = check(args.compiler, library, root / "entry.co", source, expected)
                correct_status += status_matches
                if error:
                    print(f"{fixture.name}:{line}: expected {expected}, got {error}")
                    failed += 1
    print(f"{correct_status}/{checked} matched the expected exit status")
    print(f"{checked - failed}/{checked} also matched silent success or the expected diagnostic code with a source location")
    summary = f"{checked} checked, {failed} failed, {pending} pending"
    if pending:
        summary += " included" if args.include_pending else " skipped"
    print(summary)
    return int(not checked or failed > 0)


if __name__ == "__main__":
    raise SystemExit(main())
