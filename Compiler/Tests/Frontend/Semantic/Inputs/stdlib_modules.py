# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

import subprocess
import sys
from pathlib import Path


def main(compiler, stdlib, consumers, bits):
    stdlib = Path(stdlib)
    consumers = Path(consumers)
    entry = stdlib / "Library.co"
    sources = [entry] + sorted(
        path for path in stdlib.rglob("*")
        if path != entry and path.suffix.lower() in {".co", ".clib"} and path.is_file()
    )
    consumers.mkdir(parents=True, exist_ok=True)

    failed = False
    for index, path in enumerate(sources):
        relative = path.relative_to(stdlib)
        source = path
        if path != entry:
            module = ".".join(relative.with_suffix("").parts)
            if module.startswith("std."):
                module = "std::" + module.removeprefix("std.")
            source = consumers / f"import-{index}.co"
            source.write_text(f"using {module};\n", encoding="utf-8")

        result = subprocess.run(
            [compiler, "--kind", "library", "--stdlib", stdlib, "--target-bits", bits, "--src", source],
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, encoding="utf-8", errors="replace",
        )
        if result.returncode or result.stdout:
            print(f"{relative.as_posix()} ({bits}-bit target, exit {result.returncode})", file=sys.stderr)
            if result.stdout:
                print(result.stdout.rstrip("\n"), file=sys.stderr)
            failed = True

    if failed:
        return 1
    print(f"Checked {len(sources)} Stdlib sources on the {bits}-bit target.")
    return 0


if __name__ == "__main__":
    sys.exit(main(*sys.argv[1:]))
