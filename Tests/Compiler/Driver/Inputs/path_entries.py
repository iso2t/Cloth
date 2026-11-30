# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

import errno
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


def check(executable, path, expected):
    result = subprocess.run([executable, path], capture_output=True, timeout=15)
    if expected is None:
        assert (result.returncode, result.stdout, result.stderr) == (1, b"", b""), result
        return
    assert (result.returncode, result.stderr) == (0, b""), result
    names = result.stdout.split(b"\0")
    assert names.pop() == b"", result.stdout
    assert sorted(names) == sorted(name.encode("utf-8") for name in expected), names


def main():
    executable = Path(sys.argv[1]).resolve()
    with TemporaryDirectory(dir=executable.parent) as temporary:
        root = Path(temporary) / "café directory"
        root.mkdir()
        files = [".hidden", "..keep", "café 😀.txt"]
        for name in files:
            (root / name).touch()
        (root / "empty").mkdir()
        (root / "nested").mkdir()
        (root / "nested" / "grandchild").touch()
        check(executable, root, [*files, "empty", "nested"])
        check(executable, root / "empty", [])
        check(executable, root / "nested", ["grandchild"])
        check(executable, root / "missing", None)
        check(executable, root / files[0], None)

        # Span multiple native enumeration buffers, then make one name unreadable as Cloth text.
        many = Path(temporary) / "many"
        many.mkdir()
        names = [f"entry-{i:03}" for i in range(200)]
        for name in names:
            (many / name).touch()
        check(executable, many, names)
        invalid = "z-\ud800" if os.name == "nt" else os.fsdecode(b"z-\xff")
        try:
            (many / invalid).touch()
        except OSError as error:
            # Some filesystems reject malformed names at creation time.
            if error.errno not in (errno.EINVAL, errno.EILSEQ):
                raise
        else:
            check(executable, many, None)


if __name__ == "__main__":
    main()
