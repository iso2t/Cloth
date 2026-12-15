# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

import subprocess
import sys
from pathlib import Path


def exact(*literals):
    return {literal: literal for literal in literals}


def boundaries(bits):
    # Each row supplies the same interval and candidates to the checker and to a runtime write.
    yield "signed12", "int<12>", "-2048..-2046", exact("-2048", "-2047"), "-2046"
    yield "unsigned12", "unsigned int<12>", "4094..=4095", exact("4094", "4095"), "4093"
    wide = "18446744073709551617..18446744073709551618"
    yield "wideEnd", "int<96>", wide, exact("18446744073709551617"), "18446744073709551618"
    yield "wideLowWord", "int<96>", wide, exact("18446744073709551617"), "1"

    # Leave one representable value above the upper bound on both targets.
    for kind, upper in (("isize", 2 ** 31 - 2), ("usize", 2 ** 32 - 2)):
        if bits == 64:
            upper = 2 ** 32
        yield kind, kind, f"0..={upper}", exact(str(upper)), str(upper + 1)

    yield "half", "float<16>", "1.0..=1.0001", {"1.0": "1.0", "1.0001": "1.0"}, "1.0009765625"
    yield "single", "float<32>", "16777216.0..=16777217.0", {"16777216.0": "16777216.0",
                                                             "16777217.0": "16777216.0"}, "16777218.0"
    yield "doubleEdge", "float<64>", "16777216.0..16777217.0", exact("16777216.0", "16777216.5"), "16777217.0"
    for width in (16, 32, 64):
        yield f"power{width}", f"float<{width}>", "(2.0 ** -2.0)..=(2.0 ** 3.0)", exact("0.25", "8.0"), "8.5"
        for name, numerator in (("nan", "0.0"), ("positiveInfinity", "1.0"), ("negativeInfinity", "-1.0")):
            yield f"{name}{width}", f"float<{width}>", "0.0..=0.0", exact("0.0", "-0.0"), f"{numerator} / 0.0"


def invalid_bounds(bits):
    for kind, interval in (("int<12>", "-2049..=0"), ("int<12>", "0..=2048"),
                           ("unsigned int<12>", "-1..=1"), ("unsigned int<12>", "0..=4096")):
        yield kind, interval, f"[C3004] Error: Integer literal is outside {kind}"
    if bits == 32:
        for kind in ("isize", "usize"):
            yield kind, "0..=4294967296", f"[C3004] Error: Integer literal is outside {kind}"
    empty = "[C3143] Error: The lower constraint bound must be less than the exclusive upper bound"
    yield "float<16>", "1.0..1.0001", empty
    yield "float<32>", "16777216.0..16777217.0", empty
    for width, overflow in ((16, 16), (32, 128), (64, 1024)):
        for interval in ("(0.0 / 0.0)..=0.0", "0.0..=(1.0 / 0.0)", "(-1.0 / 0.0)..=0.0",
                         "((-1.0) ** 0.5)..=0.0", f"0.0..=(2.0 ** {overflow}.0)"):
            yield f"float<{width}>", interval, "[C3143] Error: A floating range requires finite values"


def expect_diagnostic(compiler, path, bits, declaration, expected):
    path.write_text(f"fn probe() {{ {declaration} }}\n", encoding="utf-8")
    result = subprocess.run([compiler, "--target-bits", str(bits), "--src", path],
                            capture_output=True, text=True, encoding="utf-8")
    if result.returncode != 1 or result.stdout or result.stderr.splitlines()[:1] != [expected]:
        sys.exit(f"{bits}-bit check of {declaration}\nExpected {expected}\n"
                 f"Exit {result.returncode}\n{result.stdout}{result.stderr}")


def write_program(compiler, directory, bits):
    probe = directory / "diagnostic.co"
    for kind, interval, error in invalid_bounds(bits):
        expect_diagnostic(compiler, probe, bits, f"{kind} value {{ .constraint = {interval} }} = 0;", error)

    functions, accepted, rejected = [], [], []
    for status, (name, kind, interval, inside, outside) in enumerate(boundaries(bits), start=2):
        binding = f"{kind} value {{ .constraint = {interval} }}"
        expect_diagnostic(compiler, probe, bits, f"{binding} = {outside};",
                          "[C3144] Error: Value is outside the constraint on 'value'")
        check = f"check_{name}"
        first, *remaining = inside
        functions.append(f"fn<{kind}> {check}(final {kind} input, bool borrowed) {{")
        functions.append(f"    {binding} = {first};")
        for literal in remaining:
            functions.append(f"    value = {literal};")
        functions.extend(["    if (borrowed) {", f"        {kind}& slot = value;", "        slot = input;",
                          "    } else value = input;", "    return value;", "}", ""])
        for index, (literal, stored) in enumerate(inside.items()):
            expected = f"expected_{name}_{index}"
            accepted.append(f"    {kind} {expected} := {stored};")
            accepted.append(f"    if ({check}({literal}, borrowed) != {expected}) return {status};")
            if literal in ("0.0", "-0.0"):
                sign = "<" if literal == "0.0" else ">"
                accepted.append(f"    if (1.0 / {check}({literal}, borrowed) {sign} 0.0) return {status};")
        rejected.append(f'    if (mode == "{name}") {{ {check}({outside}, borrowed); return {status}; }}')

    entry = ["pub fn<int> main(string[] args) {", "    string mode := args[0];", "    bool borrowed := args::size > 1;",
             *rejected,
             '    if (mode != "valid") return 1;', *accepted, "    return 42;", "}"]
    return "\n".join([*functions, *entry, ""])


def main():
    compiler, destination = sys.argv[1:]
    directory = Path(destination)
    directory.mkdir(parents=True, exist_ok=True)
    for bits in (32, 64):
        source = write_program(compiler, directory, bits)
        (directory / f"bounds{bits}.co").write_text(source, encoding="utf-8")


if __name__ == "__main__":
    main()
