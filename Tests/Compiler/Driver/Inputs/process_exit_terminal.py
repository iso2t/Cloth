# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

import errno
import os
import subprocess
import sys


def diagnostic(command, status, env, terminal):
    if not terminal:
        run = subprocess.run(command, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, env=env, timeout=15)
        assert run.returncode == status, run
        return run.stderr
    reader, writer = os.openpty()
    try:
        try:
            run = subprocess.run(command, stdout=subprocess.DEVNULL, stderr=writer, env=env, timeout=15)
            assert run.returncode == status, run
        finally:
            os.close(writer)
        data = bytearray()
        try:
            while chunk := os.read(reader, 4096):
                data.extend(chunk)
        except OSError as error:
            if error.errno != errno.EIO:  # Linux signals the end of a PTY this way.
                raise
        return data
    finally:
        os.close(reader)


def style(report):
    return b"\x1b[" in report, "─".encode() in report


def main():
    program, compiler, invalid_source = sys.argv[1:]
    for terminal, term, no_color in [(True, "xterm", ""), (True, "xterm", "1"), (True, "dumb", ""), (False, "xterm", "")]:
        env = dict(os.environ, LC_ALL="C.UTF-8", TERM=term, NO_COLOR=no_color)
        compiler_report = diagnostic([compiler, "--src", invalid_source], 1, env, terminal)
        exit_report = diagnostic([program], 7, env, terminal)
        assert b"C2010" in compiler_report and b"C5000" in exit_report
        assert style(exit_report) == style(compiler_report), (exit_report, compiler_report)
        assert style(exit_report)[0] == (terminal and term != "dumb" and not no_color)


if __name__ == "__main__":
    main()
