# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

import os
import subprocess
import sys


def diagnostic(command, status, env, terminal):
    if not terminal:
        run = subprocess.run(command, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, env=env, timeout=15)
        assert run.returncode == status, run
        return run.stderr
    reader, writer = os.openpty()
    with os.fdopen(reader, "rb", buffering=0) as report, os.fdopen(writer, "wb") as tty:
        run = subprocess.run(command, stdout=subprocess.DEVNULL, stderr=tty, env=env, timeout=15)
        assert run.returncode == status, run
        # macOS can discard unread output when the last PTY writer closes.
        os.set_blocking(reader, False)
        return report.read() or b""


def style(report):
    return b"\x1b[" in report, "─".encode() in report


def main():
    program, compiler, invalid_source, *target_args = sys.argv[1:]
    for terminal, term, no_color in [(True, "xterm", ""), (True, "xterm", "1"), (True, "dumb", ""), (False, "xterm", "")]:
        env = dict(os.environ, LC_ALL="C.UTF-8", TERM=term, NO_COLOR=no_color)
        compiler_report = diagnostic([compiler, *target_args, "--src", invalid_source], 1, env, terminal)
        exit_report = diagnostic([program], 7, env, terminal)
        assert b"C2010" in compiler_report, compiler_report
        assert b"C5000" in exit_report, exit_report
        assert style(exit_report) == style(compiler_report), (exit_report, compiler_report)
        assert style(exit_report)[0] == (terminal and term != "dumb" and not no_color)


if __name__ == "__main__":
    main()
