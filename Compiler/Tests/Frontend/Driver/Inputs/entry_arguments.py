# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

import os
import subprocess
import sys


def check(executable, args, status, stdout=b"", stderr=b"", exit_site=None):
    result = subprocess.run([executable, *args], capture_output=True, timeout=15)
    assert (result.returncode, result.stdout) == (status, stdout), (args, result)
    if exit_site is None:
        assert result.stderr == stderr, (args, result.stderr)
    else:
        lines = result.stderr.splitlines()
        assert len(lines) >= 3, (args, result.stderr)
        assert lines[0] == f"[C5000] Error: std::exit requested status {status}".encode(), result.stderr
        assert exit_site in lines[1], result.stderr


def main():
    executable, mode = sys.argv[1:]
    message = 'quoted "word" \\ \u96ea\U0001f600'
    if mode == "status":
        check(executable, [], 0xfffffffe if os.name == "nt" else 254)
        return
    check(executable, [], 42)
    if mode == "nullable":
        check(executable, [""], 7, exit_site=b"nullable-entry-arguments.co:12:10")
        check(executable, [message], 7, message.encode("utf-8"), exit_site=b"nullable-entry-arguments.co:12:10")
    else:
        check(executable, ["", "a b", message], 7, message.encode("utf-8"), exit_site=b"entry-arguments.co:10:10")
        if os.name != "nt":
            error = b"Cloth runtime error: invalid Unicode in process arguments\n"
            for invalid in (b"\xc0\xaf", b"\xed\xa0\x80", b"\xf4\x90\x80\x80", b"\xf0\x9f"):
                check(executable, [invalid], 1, stderr=error)
            check(executable, [b"", message.encode("utf-8"), b"bad\xff"], 1, stderr=error)


if __name__ == "__main__":
    main()
