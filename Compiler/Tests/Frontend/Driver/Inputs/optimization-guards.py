# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Compare the exact runtime result of the same Cloth IR at LLVM O0 and O3."""

import subprocess
import sys


BOUNDS = "Cloth runtime error: array index out of bounds\n"
ARRAY = "Cloth runtime error: access to an invalidated array element\n"
OBJECT = "Cloth runtime error: access to a deleted class instance\n"

CASES = {
    "fixed": [((), None)] + [((mode,), BOUNDS) for mode in ("past-end", "negative", "empty")],
    "matrix": [((), None)] + [
        ((mode,), BOUNDS) for mode in (
            "row-negative", "row-past-end", "col-negative", "col-past-end",
            "empty-rows", "empty-cols", "middle-past-end",
        )
    ],
    "array": [((), None)] + [
        ((mode,), ARRAY) for mode in (
            "reserve", "append", "remove", "insert", "clear", "replace",
            "later", "rhs", "compound", "index", "field",
        )
    ] + [(("bounds",), BOUNDS), (("owner",), OBJECT)],
    "class": [((), None)] + [(tuple("abcdef"[:count]), OBJECT) for count in range(1, 7)],
    "lifetime": [((), None)] + [
        ((mode,), ARRAY) for mode in ("outer", "later", "rhs", "inner", "replace", "reuse")
    ] + [((mode,), OBJECT) for mode in ("owner", "recycle")],
    "wide": [((), None), (("live",), None)] + [
        ((mode,), BOUNDS) for mode in ("wide-fixed", "wide-growable", "negative-growable", "empty")
    ] + [(("stale",), OBJECT)],
    "traversal": [((), None)],
    "equality": [((), None)],
}


def result(command):
    process = subprocess.run(command, capture_output=True, text=True, check=False)
    return process.returncode, process.stdout, process.stderr


def main(prefix):
    checked = 0
    for name, paths in CASES.items():
        for args, error in paths:
            results = [result([f"{prefix}.{name}.O{level}.exe", *args]) for level in (0, 3)]
            expected = (42, "", "") if error is None else (1, "", error)
            if results[0] != expected or results[1] != expected:
                raise AssertionError(f"{name} {args}: expected {expected!r}, O0={results[0]!r}, O3={results[1]!r}")
            checked += 1
    print(f"{checked} lifetime and bounds paths matched at LLVM O0 and O3")


if __name__ == "__main__":
    main(sys.argv[1])
