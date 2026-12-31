# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Exercise source spans and every checking path, including unreachable assembly."""

from pathlib import Path
import subprocess
import sys


def main():
    compiler, directory, *flags = sys.argv[1:]
    root = Path(directory)
    root.mkdir(exist_ok=True)
    source, output = root / "source.co", root / "previous"
    output.write_text("preserve me")
    driver = [compiler, *flags, "--kind", "executable", "--src", source]

    def reject(text, diagnostic, *modes):
        source.write_bytes((text + "\r\npub fn<int> main() = 0;\r\n").encode())
        for mode in modes or ("",):
            args = [*driver, "--emit", mode, "-o", output] if mode else driver
            proc = subprocess.run(args, text=True, capture_output=True, timeout=15)
            assert proc.returncode == 1 and not proc.stdout, (text, mode, proc)
            assert diagnostic in proc.stderr and source.name in proc.stderr, (text, mode, proc.stderr)
            assert output.read_text() == "preserve me"

    native = list(driver)
    for triple, operands, detail in [
        ("aarch64-unknown-linux-gnu", "x0 -> _, w0 -> _", "Overlapping register"),
        ("aarch64-unknown-linux-gnu", "x18 -> _", "unavailable register"),
        ("aarch64-unknown-linux-gnu", "w29 -> _", "unavailable register"),
        ("aarch64-unknown-linux-gnu", "x30 -> _", "unavailable register"),
        ("aarch64-unknown-linux-gnu", "sp -> _", "unavailable register"),
        ("aarch64-unknown-linux-gnu", "eax -> _", "unavailable register"),
        ("x86_64-unknown-linux-gnu", "rax -> _, eax -> _", "Overlapping register"),
        ("x86_64-unknown-linux-gnu", "r15b -> _, r15w -> _", "Overlapping register"),
        ("i686-unknown-linux-gnu", "rax -> _", "unavailable register"),
        ("i686-unknown-linux-gnu", "r8b -> _", "unavailable register"),
        ("i686-unknown-linux-gnu", "sil -> _", "unavailable register"),
    ]:
        bits = "32" if triple.startswith("i686") else "64"
        driver = [compiler, "--target", triple, "--target-bits", bits, "--src", source]
        reject(f"fn f() {{ interop<ASM>({operands}) {{ nop }} }}", detail)
    driver = native

    for operands, detail in [
        ("eax <- wide", "requires a 32-bit integer"),
        ("eax <- readOnly", "requires a 32-bit integer"),
        ("eax <- false", "requires a 32-bit integer"),
        ("eax <- 1.5", "requires a 32-bit integer"),
        ("ebx -> a, bx -> _", "Overlapping register"),
        ("al -> _, ax -> _", "Overlapping register"),
        ("edx -> a, eax <-> a", "Duplicate assembly output"),
        ("bx -> readOnly", "Cannot reassign final parameter"),
        ("ecx -> 1", "mutable local"),
        ("edx -> array[0]", "mutable local"),
        ("eax -> fixed", "immutable binding"),
        ("ah -> _", "unavailable register"),
        ("ebp -> _", "unavailable register"),
        ("esp -> _", "unavailable register"),
        ("no_register <- a", "unavailable register"),
        ("xmm1 -> _", "unavailable register"),
        ("ax <- _", "requires a value"),
        ("eax <-> _", "requires a value"),
        ("flags <-> _", "assembly resource"),
        ("memory <- a", "assembly resource"),
        ("flags <- _, flags -> _", "assembly resource"),
        ("memory <- _, memory <- _", "assembly resource"),
        ("eax -> a ebx <- a", "[C2000]"),
        ("eax <- > a", "[C2006]"),
        ("eax = a", "[C2000]"),
    ]:
        reject("fn bad(int a, int<64> wide, final int<16> readOnly) { int fixed := 0; int[] array = [1]; "
               f"interop<ASM>({operands}) {{ nop }} }}", detail)

    for signature in [
        "fn<T> generic<T>(T n)",
        "fn<int> optional(int n ?: 1)",
        "fn<int, int> pair()",
        "fn<int<24>> unsupported()",
        "fn bytes(unsigned int<8>[] n)",
        "fn text(string s)",
    ]:
        reject(signature + ' = interop<ASM>("symbol");', "[C3162]")

    for param in ("int* n", "int& n"):
        reject(f'fn f({param}) = interop<ASM>("symbol");', "[C3146]")
    reject('fn f() = interop<ASM>("");', "assembly symbol name")
    reject('fn f() = interop<ASM>("bad name");', "assembly symbol name")
    reject('fn f() = interop<ASM> { ret }', "[C2013]")
    reject('interop<ASM> { /* } */', "[C1015]")
    reject('interop<Asm> { nop }', "Supported languages are C, ASM")
    reject('fn f() { interop<C> { return; } }', "cannot be used as a statement")
    reject('interop<ASM, AArch64> { add w0, w0, #2 }', "[C3163]")
    reject('interop<ASM,> { nop }', "[C2000]")
    reject('interop<ASM, x86_64, Intel, ATT> { nop }', "[C2000]")
    reject('fn f() { interop<ASM>() { nop } }', "[C2000]")
    reject('interop<ASM, x86_64, Other> { nop }', "[C3163]")
    for op in ("ret", "rep ret", "call external", "jmp somewhere_else", "jmp 1f", "1: jmp 1f", "jmp 1b"):
        reject(f"fn f() {{ interop<ASM> {{ {op} }} }}", "[C3162]")

    for begin, end in [
        ("interop<ASM> {", "}"),
        ("fn f() = interop<ASM> {", "};"),
        ("fn f() { interop<ASM> {", "} }"),
    ]:
        for bad in ("no_such_instruction", "mov eax, al"):
            reject(begin + "\r\n    # comment with } and é\r\n    " + bad + "\r\n" + end,
                   "source.co:3:5: error:", "", "llvm-ir", "assembly", "object")


if __name__ == "__main__":
    main()
