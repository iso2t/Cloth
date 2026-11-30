# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

from multiprocessing.connection import Listener
import os
import subprocess
import sys


def main():
    # Give the file fixture a readable pipe to open by path on each host.
    if os.name == "nt":
        with Listener(family="AF_PIPE") as pipe:
            return subprocess.run([*sys.argv[1:], pipe.address], timeout=15).returncode
    return subprocess.run([*sys.argv[1:], "/dev/stdin"], input=b"", timeout=15).returncode


if __name__ == "__main__":
    sys.exit(main())
