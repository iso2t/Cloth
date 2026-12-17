# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Check the installed driver from outside the project directory."""

from pathlib import Path
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory


def main():
    compiler, bootstrap, stdlib = (Path(value).resolve() for value in sys.argv[1:])
    with TemporaryDirectory() as tmp:
        root = Path(tmp)
        binary = root / "installed" / bootstrap.name
        binary.parent.mkdir()
        shutil.copy2(bootstrap, binary)
        bundled = binary.parent / "lib/cloth/stdlib"
        work = root / "unrelated"
        work.mkdir()

        def run(driver, *flags):
            result = subprocess.run([driver, *flags], cwd=work, capture_output=True, timeout=30)
            return result.returncode, result.stdout, result.stderr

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
        flags = ("--stdlib", "override", "--src", "main.co")
        expected = run(compiler, *flags)
        assert expected[0] == 1 and expected[2].startswith(b"[C3136]"), expected
        assert run(binary, *flags) == expected

        for flags in (("--help",), ("--version",), ("--help", "--unknown"), ("--print-target", "-o", "x"),
                      ("--target-bits",), ("--emit-object", "x"), ("--src", "app.co", "-o", "x"),
                      ("--extern", "X=a", "--extern", "X=b"), ("--module-name", "foo", "--kind", "executable"),
                      ("--source-module", "X.Raw=a", "--src", "app.co"), ("--source-module", "oops")):
            assert run(binary, *flags) == run(compiler, *flags), flags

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


if __name__ == "__main__":
    main()
