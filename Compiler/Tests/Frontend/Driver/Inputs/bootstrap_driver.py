# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Check the installed driver from outside the project directory."""

from pathlib import Path
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory


def main():
    compiler, bootstrap, stdlib = (Path(value).resolve() for value in sys.argv[1:4])
    native_bits, *cross_bits = sys.argv[4:]
    with TemporaryDirectory() as tmp:
        root = Path(tmp)
        binary = root / "installed" / bootstrap.name
        binary.parent.mkdir()
        shutil.copy2(bootstrap, binary)
        bundled = binary.parent / "lib/cloth/stdlib"
        work = root / "unrelated"
        work.mkdir()

        def run(driver, *flags):
            if driver == compiler and "--target-bits" not in flags:
                flags = ("--target-bits", native_bits, *flags)
            result = subprocess.run([driver, *flags], cwd=work, capture_output=True, timeout=30)
            return result.returncode, result.stdout, result.stderr

        def compare(*flags):
            expected = run(compiler, *flags)
            actual = run(binary, *flags)
            assert actual == expected, (flags, expected, actual)
            return expected

        # A relocated toolchain can supply modules without a standard prelude.
        (bundled / "cloth").mkdir(parents=True)
        (bundled / "cloth/Probe.co").write_text("pub fn bundled() {}")
        (work / "main.co").write_text("using cloth.Probe: bundled;")
        assert run(binary, "--src", "main.co") == (0, b"", b"")
        shutil.copytree(stdlib, bundled, dirs_exist_ok=True)

        # A relative override takes priority. Diagnostics identify the imported file.
        (work / "override/std").mkdir(parents=True)
        (work / "override/std/paths.co").write_text(
            'namespace std { fn<bool> status(string p) = intrinsic "io.path.directory_status"; }'
        )
        (work / "main.co").write_text("using std::paths;")
        expected = compare("--stdlib", "override", "--src", "main.co")
        assert expected[0] == 1 and expected[2].startswith(b"[C3136]"), expected

        # With a shared source and library root, Other is a library module
        # but cannot supply an intrinsic reserved for std/strings.co.
        (work / "Other.co").write_text(
            'namespace std { pub fn<string?> decode(unsigned int<8>[] data) = intrinsic "text.utf8.decode"; }'
        )
        (work / "main.co").write_text("using Other: std;")
        sources = ["main.co", "./main.co"]
        if sys.platform == "win32":
            sources.append(r".\main.co")
        for source in sources:
            expected = compare("--stdlib", ".", "--src", source)
            assert expected[0] == 1 and b"registered declaration in std/strings.co" in expected[2], expected

        for flags in (("--help",), ("--version",), ("--help", "--unknown"), ("--print-target",), ("--print-target", "-o", "x"),
                      ("--target-bits",), ("--emit-object", "x"), ("--src", "app.co", "-o", "x"),
                      ("--extern", "X=a", "--extern", "X=b"), ("--module-name", "foo", "--kind", "executable"),
                      ("--source-module", "X.Raw=a", "--src", "app.co"), ("--source-module", "oops")):
            compare(*flags)

        (work / "app.co").write_text("using Generated: word; pub fn<int> main() = word().charAt(0).toInt();")
        (work / "value.co").write_text('pub fn<string> word() = "*";')
        flags = ("--src", "app.co", "--kind", "executable", "--source-module", "Generated=value.co")
        assert run(binary, *flags) == (0, b"", b"")
        assert run(binary, *flags, "--stdlib", "missing")[0] == 1
        target = run(compiler, "--print-target")[1].decode().strip()
        for driver in (compiler, binary):
            extra = ("--target", target) if driver == binary else ()
            result = run(driver, *flags, *extra, "--emit", "llvm-ir", "--emit-object", "app.ll")
            assert result == (0, b"", b""), result
            contents = (work / "app.ll").read_bytes()
            if driver == compiler:
                reference = contents
            else:
                assert contents == reference
            (work / "app.ll").unlink()

        # A field needs a layout at its use, even in another source file.
        # Rejection must leave an existing output and its directory intact.
        app = work / "app.co"
        module = work / "value.co"
        app.write_text("using value: read; pub fn<int> main() = read();")
        flags = ("--kind", "executable", "--src", "app.co")
        prior = work / "previous.o"
        prior.write_bytes(b"previous object")
        contents = set(work.iterdir())
        for width in (native_bits, *cross_bits):
            target_flags = ("--target-bits", width)
            status, target, _ = run(compiler, "--print-target", *target_flags)
            assert status == 0, width
            def array(extent):
                return f"typedef<enum> Mode(pub int{extent}? values = null) {{ pub On; }}"

            # Two half-address-space arrays overflow together. LLVM 18 can
            # already wrap a single 64-bit target's field size in bits.
            extent = "[536870912]" if width == "32" else "[2147483648][1073741824]"
            combined = (f"typedef<struct> Batch {{ pub int{extent}? first, pub int{extent}? last; }} "
                        "typedef<enum> Mode(pub Batch values = {null, null}) { pub On; }")
            cases = [
                (combined, False),
                (array("[0xffffffff][0xffffffff]"), False),
                (array("[1073741823]"), width == "64"),  # The nullable tag and padding add four bytes.
                (array("[0][2]"), True),
            ]
            if width == "64":
                # Exercise aggregate overflow even on LLVM versions that
                # reject the larger individual buffers above.
                fields = ", ".join(f"pub int<8>[{1 << 60}]? part{i}" for i in range(16))
                values = ", ".join(["null"] * 16)
                cases.append((f"typedef<struct> Batch {{ {fields}; }} "
                              f"typedef<enum> Mode(pub Batch values = {{{values}}}) {{ pub On; }}", False))
                cases.append((array("[0x100000000]"), True))  # An extent can use the high word of usize.
            for declaration, fits in cases:
                module.write_text(declaration + "\npub fn<int> read() { Mode.On.values; return 42; }")
                args = (*flags, *target_flags)
                assert run(binary, *args) == (0, b"", b"")
                if fits:
                    emit = (*args, "--emit", "llvm-ir", "-o", "ok.ll")
                    output = work / "ok.ll"
                    assert run(compiler, *emit) == (0, b"", b"")
                    reference = output.read_bytes()
                    output.unlink()
                    assert run(binary, "--target", target.decode().strip(), *emit) == (0, b"", b"")
                    assert output.read_bytes() == reference
                    output.unlink()
                    continue
                for kind in ("llvm-ir", "assembly", "object"):
                    emit = (*args, "--emit", kind, "-o", prior.name)
                    expected = compare(*emit)
                    assert expected[:2] == (1, b"") and expected[2].startswith(b"[C4040]"), expected
                    assert b"value.co:2:" in expected[2] and b"unsupported enum payload field" in expected[2]
                    assert prior.read_bytes() == b"previous object" and set(work.iterdir()) == contents

        app.write_text("pub fn<int> main() = 42;")
        for output in ("missing/answer.o", "override", "app.co"):
            args = (*flags, "--emit-object", output)
            assert compare(*args)[0] == 1
        subprocess.run([sys.executable, Path(__file__).with_name("fail_object_write.py"), binary, app, prior],
                       check=True, timeout=30)


if __name__ == "__main__":
    main()
