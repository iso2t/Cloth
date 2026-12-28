# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

import json
import os
import sys
from collections import Counter
from html import escape
from pathlib import Path

import semantic_cases


def lit_results(path):
    with path.open(encoding="utf-8") as source:
        report = json.load(source)
    cases = [(case["code"], case["name"], float(case["elapsed"] or 0)) for case in report["tests"]]
    return float(report["elapsed"]), cases


def main(directory):
    lines = [
        "## Test results", "",
        "| Runner | Executed | Elapsed | Outcomes | Slowest case |",
        "| --- | ---: | ---: | --- | --- |",
    ]
    errors = []
    reports = [("LLVM lit", "lit.json")]
    if (directory / "bit-slicing-32.json").exists():
        reports.append(("32-bit x86 bit slices and helpers", "bit-slicing-32.json"))
    if (directory / "ubsan-lit.json").exists():
        reports.append(("Runtime UBSan", "ubsan-lit.json"))
    if (directory / "asan-lit.json").exists():
        reports.append(("ASan and UBSan", "asan-lit.json"))
    for runner, filename in reports:
        try:
            elapsed, cases = lit_results(directory / filename)
        except (OSError, ValueError, KeyError, TypeError) as error:
            errors.append(f"Could not read {filename} ({error})")
            lines.append(f"| {runner} | — | — | Report unavailable | — |")
            continue

        counts = Counter(outcome for outcome, _, _ in cases)
        outcomes = ", ".join(f"{count} {outcome}" for outcome, count in sorted(counts.items()))
        executed = [
            (seconds, name) for outcome, name, seconds in cases
            if outcome not in {"EXCLUDED", "UNSUPPORTED", "DISABLED", "SKIPPED"}
        ]
        slowest = "—"
        if executed:
            seconds, name = max(executed)
            label = escape(name).replace("|", "&#124;")
            slowest = f"<code>{label}</code> ({seconds:.3f} s)"
        else:
            errors.append(f"{runner} ran zero cases.")
        lines.append(f"| {runner} | {len(executed)} | {elapsed:.3f} s | {outcomes or '—'} | {slowest} |")

    snippets = Counter(mode for path in semantic_cases.fixtures()
                       for _, mode, *_ in semantic_cases.cases(path))
    lines.extend(["", f"The semantic compatibility fixtures contain {snippets['EXPECT']} active examples "
                  f"and {snippets['PENDING']} pending examples. Each lit test can check multiple examples. "
                  "`make test-parity` includes pending examples and checks exit status, diagnostic codes "
                  "and the presence of source locations."])

    if errors:
        lines.extend(["", *errors])
    summary = "\n".join(lines) + "\n"
    print(summary, end="")
    if "GITHUB_STEP_SUMMARY" in os.environ:
        with open(os.environ["GITHUB_STEP_SUMMARY"], "a", encoding="utf-8") as output:
            output.write(summary)
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main(Path(sys.argv[1])))
