# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Compare bootstrap lexer output, diagnostics and exit status with the native driver."""

import subprocess
import sys
from pathlib import Path


def run(program, *args):
    result = subprocess.run([program, *args], capture_output=True, timeout=15)
    return result.returncode, result.stdout, result.stderr


def main():
    compiler, bootstrap, directory, frontend, *target_args = sys.argv[1:]
    scratch = Path(directory)
    scratch.mkdir(exist_ok=True)

    def compare(path, mode="-L"):
        args = (mode, "--src", path)
        expected = run(compiler, *target_args, *args)
        actual = run(bootstrap, *args)
        for field, want, got in zip(("status", "stdout", "stderr"), expected, actual):
            if want != got:
                raise AssertionError(f"{args} {field}: expected {want!r}, got {got!r}")
        return expected

    _, table, errors = compare(Path(frontend) / "lexer/lexer.co")
    assert table and not errors, errors

    for mode in ("-L", "-P", "-S"):
        _, output, errors = compare(Path(__file__).parents[1] / "grouped-bindings.co", mode)
        assert output and not errors, (mode, errors)

    source = scratch / "lex 計算.CLIB"
    for text in (
        "",
        "pub fn<bool> ready() = true; // eof",
        "auto namespace intrinsic private _ _x _𐐀٢ e\u0301 fn\u0301",
        "+ ++ += - -- -= * ** *= **= / /= % %= = := == === != ! && &&= & || ||= | ^ << >> &= |= ^= <<= >>= "
        "> < >= <= -> <- ? ?. ?: ?:: ?... . .. ..= ... () {} [] []? []= , : ` ~ # :: ; _",
        "x?:=y; x ?: = y; x** = 2; a && = b; c || = d; flags|=mask|enabled|;",
        "0xFE_01 0o71 0b10_11 ４.２E+𝟘_𝟙F 1.f 7I 1..2 1.foo 0x1e3",
        "// line\r\n/* comment\r\n */\r\"\"\"é\n\0🐈\"\"\" \t'λ' '\\\\' \"\\n\\t\"",
        '#"{{{1}}} {#"inner {2}"}" /* gap */\n"next { {3} }"',
        'interop\n<C> { char *s = "}"; // }\n /\\\n* } */ if (1) <% int x; %> }',
        'interop<ASM, AArch64> { ld1 {v0.16b}, [x1], #16 }',
        'interop<ASM, x86_64>(eax <-> a, flags -> _) { /* } */ inc eax # 1 }\n}',
    ):
        source.write_bytes(text.encode("utf-8"))
        _, table, errors = compare(source)
        assert table and not errors, text
        assert run(bootstrap, source) == (0, table, b""), text
    # A bare path is the convenience token dump. --src selects the
    # native driver's check mode unless an inspection flag is present.
    source.write_text("pub fn<int> main() = 42;", encoding="utf-8")
    assert run(bootstrap, "--src", source) == run(compiler, *target_args, "--src", source) == (0, b"", b"")
    compare(source, "-l")

    for text in (
        "計算 🐈", "/* open", "𝟜_", '"open', '"""open', '"\\é"', '"a\r\n',
        "'", "''", "'ab'", '#"a {#"b {1', '#"ok }', "0b2", "interop<C> {", "interop<ASM> {", "interop<Unknown> {}",
        "1.0E+", "1e2i", "1e_2", "0x𝟜", "foo\r\n// skip\r$",
    ):
        source.write_bytes(text.encode("utf-8"))
        status, output, errors = compare(source)
        assert status == 1 and not output and errors, text

    compare(source, "-l")
    source.write_bytes(b"ok \xf0\x80\x80")
    compare(source)
    compare(scratch / "missing.co")
    compare(scratch / "..co")
    compare(scratch / "unsupported.txt")


if __name__ == "__main__":
    main()
