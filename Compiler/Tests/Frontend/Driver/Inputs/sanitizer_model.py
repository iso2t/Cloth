# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Generate deterministic array operations and check sanitized runtime results."""

import os
import subprocess
import sys
from pathlib import Path


BOUNDS = "Cloth runtime error: array index out of bounds\n"
ARRAY = "Cloth runtime error: access to an invalidated array element\n"
OBJECT = "Cloth runtime error: access to a deleted class instance\n"
MUTATION = "Cloth runtime error: cannot mutate an array during cleanup\n"
DESTRUCTION = "Cloth runtime error: access to a class instance during destruction\n"


class Sequence:
    def __init__(self, seed):
        self.state = seed

    def next(self):
        self.state = (1664525 * self.state + 1013904223) & 0xFFFFFFFF
        return self.state


def emit_sequence(number):
    random = Sequence(number + 1)
    values = []
    saved = []
    lines = [f"fn<int> sequence_{number}() {{", "    int[] values = [];", "    int[] saved = [];"]

    def add(step, statement):
        lines.append(f"    {statement}")
        failure = 64 + 40 * number + step
        lines.append(f"    if (values::size != {len(values)} || saved::size != {len(saved)}) return {failure};")
        for index, value in enumerate(values):
            lines.append(f"    if (values[{index}] != {value}) return {failure};")
        for index, value in enumerate(saved):
            lines.append(f"    if (saved[{index}] != {value}) return {failure};")

    # Force a copy followed by mutations before the pseudo-random part.
    prefix = (
        ("append", 7), ("copy", 0), ("reserve", 12), ("insert", 9),
        ("remove", 0), ("set", 42), ("clear", 0), ("restore", 0),
    )
    for step in range(40):
        if step < len(prefix):
            operation, value = prefix[step]
        else:
            choices = ("append", "insert", "remove", "clear", "reserve", "set", "copy", "restore")
            operation = choices[(random.next() >> 16) % len(choices)]
            if not values and operation in ("remove", "set"):
                operation = "append"
            if len(values) >= 10 and operation in ("append", "insert"):
                operation = "remove"
            value = (random.next() >> 16) % 97 - 48

        if operation == "append":
            values.append(value)
            add(step, f"values.append({value});")
        elif operation == "insert":
            index = (random.next() >> 16) % (len(values) + 1) if step >= len(prefix) else 0
            values.insert(index, value)
            add(step, f"values.insert({index}, {value});")
        elif operation == "remove":
            index = (random.next() >> 16) % len(values) if step >= len(prefix) else 1
            removed = values.pop(index)
            add(step, f"if (values.removeAt({index}) != {removed}) return {64 + 40 * number + step};")
        elif operation == "clear":
            values.clear()
            add(step, "values.clear();")
        elif operation == "reserve":
            capacity = len(values) + 2 + (random.next() >> 16) % 24 if step >= len(prefix) else value
            add(step, f"values.reserve({capacity});")
        elif operation == "set":
            index = (random.next() >> 16) % len(values) if step >= len(prefix) else 0
            values[index] = value
            add(step, f"values[{index}] = {value};")
        elif operation == "copy":
            saved = values.copy()
            add(step, "saved = values;")
        else:
            values = saved.copy()
            add(step, "values = saved;")

    lines.extend(["    return 42;", "}", ""])
    return lines


def generate(path):
    lines = ["// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception", ""]
    for number in range(4):
        lines.extend(emit_sequence(number))
    lines.append("pub fn<int> main() {")
    lines.append("    int result = 0;")
    for number in range(4):
        lines.extend((f"    result = sequence_{number}();", "    if (result != 42) return result;"))
    lines.extend(("    return 42;", "}", ""))
    Path(path).write_text("\n".join(lines), encoding="utf-8")


def mark_ir(source, destination):
    lines = []
    count = 0
    for line in Path(source).read_text(encoding="utf-8").splitlines():
        if line.startswith("define "):
            if not line.endswith(" {") or "sanitize_address" in line:
                raise ValueError(f"unexpected LLVM function header: {line}")
            line = line[:-2] + " sanitize_address {"
            count += 1
        lines.append(line)
    if not count:
        raise ValueError(f"no LLVM function definitions in {source}")
    Path(destination).write_text("\n".join(lines) + "\n", encoding="utf-8")


CASES = {
    "model": [((), 42, "")],
    "guards": [((), 42, "")] + [
        ((mode,), 1, BOUNDS) for mode in ("wide-fixed", "wide-growable", "negative-growable", "empty")
    ] + [(("stale",), 1, OBJECT)],
    "lifetime": [((), 42, "")] + [
        ((mode,), 1, ARRAY) for mode in ("outer", "later", "rhs", "inner", "replace", "reuse")
    ] + [((mode,), 1, OBJECT) for mode in ("owner", "recycle")],
    "arrays": [((mode,), 42, "") for mode in ("nested", "row-clear", "row-replace")] + [
        ((mode,), 1, MUTATION) for mode in ("recursive", "append", "row-recursive", "row-set")
    ] + [((mode,), 1, ARRAY) for mode in ("stale", "row-stale")],
    "objects": [((mode,), 42, "") for mode in ("replacement", "nested")] + [
        (("self",), 1, DESTRUCTION), (("stale",), 1, OBJECT)
    ],
}


def check(prefix):
    total = 0
    for name, paths in CASES.items():
        for arguments, status, stderr in paths:
            environment = os.environ.copy()
            # Expected runtime failures exit before ordinary owner cleanup.
            leaks = 1 if status == 42 else 0
            environment["ASAN_OPTIONS"] = f"detect_leaks={leaks}:halt_on_error=1:exitcode=86"
            environment["UBSAN_OPTIONS"] = "halt_on_error=1:exitcode=86"
            command = [f"{prefix}.{name}.exe", *arguments]
            result = subprocess.run(command, capture_output=True, text=True, check=False, env=environment)
            actual = result.returncode, result.stdout, result.stderr
            expected = status, "", stderr
            if actual != expected:
                raise AssertionError(f"{name} {arguments}: expected {expected!r}, received {actual!r}")
            total += 1
    print(f"{total} sanitized paths matched, including 160 modeled array operations")


if __name__ == "__main__":
    if len(sys.argv) == 4 and sys.argv[1] == "mark-ir":
        mark_ir(sys.argv[2], sys.argv[3])
    elif len(sys.argv) == 3 and sys.argv[1] == "generate":
        generate(sys.argv[2])
    elif len(sys.argv) == 3 and sys.argv[1] == "check":
        check(sys.argv[2])
    else:
        sys.exit("usage: sanitizer_model.py [generate|check] PATH | mark-ir INPUT OUTPUT")
