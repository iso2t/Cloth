# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Generate a tied input and output check for every available integer register."""

import sys


def x86_registers(wide):
    for stem in ("a", "b", "c", "d", "si", "di"):
        word = stem + "x" if len(stem) == 1 else stem
        if wide or len(stem) == 1:
            yield stem + "l", 8
        yield word, 16
        yield "e" + word, 32
        if wide:
            yield "r" + word, 64
    if wide:
        for index in range(8, 16):
            for suffix, width in (("b", 8), ("w", 16), ("d", 32), ("", 64)):
                yield f"r{index}{suffix}", width


def arm_registers():
    for index in range(29):
        if index != 18:
            yield f"w{index}", 32
            yield f"x{index}", 64


def main():
    triple, bits = sys.argv[1:]
    arm = triple.startswith(("aarch64-", "arm64-"))
    registers = arm_registers() if arm else x86_registers(bits == "64")
    print("pub fn<int> main() {")
    for index, (reg, width) in enumerate(registers):
        op = f"add {reg}, {reg}, #1" if arm else f"inc {reg}"
        print(f"    int<{width}> x{index} = 41;")
        print(f"    interop<ASM>({reg} <-> x{index}) {{ {op} }}")
        print(f"    if (x{index} != 42) return 1;")
    print("    return 42;")
    print("}")


if __name__ == "__main__":
    main()
