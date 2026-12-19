# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

import os
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from multiprocessing.connection import Listener
from pathlib import Path
from tempfile import TemporaryDirectory

from fail_object_write import limit_file_size


def main():
    # On POSIX the three-byte write exceeds the child's one-byte file limit.
    # On Windows, disconnect the pipe after the writer opens it.
    windows = os.name == "nt"
    endpoint = Listener(family="AF_PIPE") if windows else TemporaryDirectory()
    with endpoint as target, ThreadPoolExecutor(max_workers=1) as reader:
        path = target.address if windows else Path(target) / "limited"
        with subprocess.Popen([sys.argv[1], "fail", path], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                              preexec_fn=None if windows else limit_file_size) as child:
            try:
                ready = reader.submit(child.stdout.readline).result(timeout=15)
                if ready.rstrip() != b"opened":
                    sys.exit(f"Writer failed to open the test stream: {ready!r}")
                if windows:
                    target.close()
                output, _ = child.communicate(input=b"\n", timeout=15)
                if output:
                    sys.exit(f"Unexpected writer output: {output!r}")
                return child.returncode
            finally:
                if child.poll() is None:
                    child.kill()


if __name__ == "__main__":
    sys.exit(main())
