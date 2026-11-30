# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

from concurrent.futures import ThreadPoolExecutor
from contextlib import nullcontext
from multiprocessing.connection import Listener
import os
import subprocess
import sys


def main():
    # Linux has a full device. On Windows, disconnect the pipe after the writer opens it.
    endpoint = Listener(family="AF_PIPE") if os.name == "nt" else nullcontext()
    with endpoint as pipe, ThreadPoolExecutor(max_workers=1) as reader:
        path = pipe.address if pipe else "/dev/full"
        with subprocess.Popen([sys.argv[1], "fail", path], stdin=subprocess.PIPE, stdout=subprocess.PIPE) as child:
            try:
                ready = reader.submit(child.stdout.readline).result(timeout=15)
                if ready.rstrip() != b"opened":
                    sys.exit(f"Writer failed to open the test stream: {ready!r}")
                if pipe:
                    pipe.close()
                output, _ = child.communicate(input=b"\n", timeout=15)
                if output:
                    sys.exit(f"Unexpected writer output: {output!r}")
                return child.returncode
            finally:
                if child.poll() is None:
                    child.kill()


if __name__ == "__main__":
    sys.exit(main())
