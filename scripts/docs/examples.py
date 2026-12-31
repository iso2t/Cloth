# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
"""Compile the examples as printed, adding only the surrounding program."""

import argparse
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

from docutils import nodes

import api
from check import read_page
import driver
import language
import projects
import stdlib


ROOT = Path(__file__).resolve().parents[2]
DOCS = ROOT / "Documentation"


def blocks(page, kind):
    """Read the literal code that a reader can copy out of a page."""
    path = DOCS / (page + ".rst")
    errors = []
    tree = read_page(path, errors)
    if errors:
        raise SystemExit("\n".join(errors))
    for node in tree.findall(nodes.literal_block):
        if kind in node["classes"]:
            # Docutils may omit line information for blocks nested in lists.
            if node.line is None:
                first = node.astext().splitlines()[0].strip()
                source = path.read_text(encoding="utf-8")
                line = next((i for i, row in enumerate(source.splitlines(), 1) if row.strip() == first), 1)
            else:
                line = node.line - len(node.rawsource.splitlines())
            yield line, node.astext()


def run(command, *, stdin="", status=0, output="", diagnostic=None, stderr="", cwd=None):
    result = subprocess.run(command, input=stdin, text=True, capture_output=True, timeout=60, cwd=cwd)
    matches = diagnostic in result.stderr if diagnostic else result.stderr == stderr
    if result.returncode != status or result.stdout != output or not matches:
        raise ValueError(f"{shlex.join(map(str, command))}\n"
                         f"Expected exit {status}, output {output!r}, stderr {stderr!r}, diagnostic {diagnostic!r}\n"
                         f"Got exit {result.returncode}, output {result.stdout!r}\n{result.stderr}")


class Examples:
    def __init__(self, compiler, work):
        target = subprocess.check_output([compiler, "--print-target"], text=True).strip()
        self.target = target
        self.compiler = compiler
        self.runtime = compiler.parent / "lib" / "cloth" / target / "libcloth_runtime.a"
        self.work = work
        self.count = 0
        self.covered = set()

    def page(self, name):
        return self.code(name, "text")

    def code(self, name, kind):
        self.covered.add((name, kind))
        self.name = name
        self.snippets = list(blocks(name, kind))
        return [text for _, text in self.snippets]

    def location(self, source=""):
        lines = [str(line) for line, text in self.snippets if text in source]
        if not lines:
            lines = [str(line) for line, _ in self.snippets]
        suffix = ":" + ",".join(lines) if lines else ""
        return f"Documentation/{self.name}.rst{suffix}"

    def run(self, command, **expected):
        try:
            run(command, **expected)
        except (ValueError, subprocess.TimeoutExpired) as error:
            raise SystemExit(f"{self.location(shlex.join(map(str, command)))}\n{error}") from error
        self.count += 1

    def test(self, source, *, check=None, reject=None, companion=None, args=(), **expected):
        """Use a boolean expression to check declarations, or run a whole example."""
        if check:
            source += "\npub fn<int> main() = if (" + check + ") 0 else 1;\n"
        unit = self.work / "example.co"
        obj = self.work / "example.o"
        exe = self.work / "example"
        unit.write_text(source + "\n", encoding="utf-8")
        compile_cmd = [self.compiler, "--stdlib", ROOT / "Compiler/Stdlib/StandardLibrary/src",
                       "--src", unit]
        if companion:
            compile_cmd.extend(["--c-source", ROOT / companion])
        try:
            if reject:
                run(compile_cmd, status=1, diagnostic=f"[{reject}]")
            else:
                run([*compile_cmd, "--kind", "executable", "--emit", "object", "-o", obj])
                run([*shlex.split(os.environ.get("CC", "cc")), obj, self.runtime, "-lm", "-o", exe])
                run([exe, *args], cwd=self.work, **expected)
        except (ValueError, subprocess.TimeoutExpired) as error:
            raise SystemExit(f"{self.location(source)}\n{source}\n{error}") from error
        self.count += 1


def functions(suite):
    def page(name):
        return suite.page("language/functions/" + name)

    add, = page("index")
    suite.test(add, check="add(2, 3) == 5")
    declarations, = page("Declarations")
    suite.test(declarations, check="square(3) == 9 && distance(3, 8) == 5")

    shift, span, amount = page("Parameters")
    suite.test(shift, check="shift(4) == 5 && shift(4, 3) == 7")
    suite.test(span, check="span(40) == 2 && span(40, 49) == 9")
    suite.test(amount, check="amount() == 7 && amount(null) == 0 && amount(3) == 3")

    difference, calls, price, order = page("Arguments")
    comparisons = [f"{call.removesuffix(';')} == 7" for call in calls.splitlines()]
    suite.test(difference, check=" && ".join(comparisons))
    suite.test(difference + "\nfn bad() = difference(10, left = 3);", reject="C3065")
    suite.test(price, check="price(10) == 12 && price(1, 10) == 11")
    suite.test(order, output="1\n2\n3\n")

    variadic, = page("Variadics")
    suite.test(variadic, check="sum(1, 2, 3) == 6 && sum([1, 2, 3]) == 6 && sum() == 0 && "
                               "matches([1, 2], 3) && matches([], expected = 0) && sum(numbers = [3, 4]) == 7")
    results, = page("ReturnValues")
    suite.test(results, status=2)
    pick, store = page("Overloading")
    suite.test(pick, check="pick(0) == 10 && pick(false) == 20")
    suite.test(store + "\nfn bad() = store(1);", reject="C3025")
    suite.test(store + "\npub fn main() { store(1 -> int<16>); }")
    indirect, = page("FunctionValues")
    suite.test(indirect, status=13)


def exercise(suite):
    functions(suite)
    language.values(suite)
    language.programs(suite)
    language.statements(suite)
    language.imports(suite)
    language.interop(suite)
    stdlib.examples(suite)
    projects.guide(suite)
    projects.projects(suite)
    projects.shipped(suite)
    projects.native(suite)
    driver.examples(suite)
    driver.commands(suite)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compiler", type=Path, default=ROOT / "build/cloth")
    parser.add_argument("--shuttle", type=Path, default=ROOT / "build/shuttle/debug/shuttle")
    args = parser.parse_args()
    api.vocabulary(args.compiler.resolve())
    api.check(args.compiler.resolve())
    api.options(args.compiler.resolve(), "compiler")
    api.options(args.shuttle.resolve(), "shuttle")
    with tempfile.TemporaryDirectory() as work:
        suite = Examples(args.compiler.resolve(), Path(work))
        suite.shuttle = args.shuttle.resolve()
        try:
            exercise(suite)
        except ValueError as error:
            raise SystemExit(f"{suite.location()}: check the examples in page order\n{error}") from error
        for folder in ("language", "stdlib", "guide", "shuttle", "compiler"):
            for path in (DOCS / folder).rglob("*.rst"):
                page = path.relative_to(DOCS).with_suffix("").as_posix()
                for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
                    if not line.strip().startswith(".. code-block::"):
                        continue
                    kind = line.split("::", 1)[1].strip()
                    if kind in ("sh", "powershell") and folder in ("guide", "shuttle"):
                        continue  # Project commands run via the isolated projects in projects.py.
                    if (page, kind) not in suite.covered:
                        raise SystemExit(f"Documentation/{page}.rst:{number}: add {kind} examples to the tests")
        print(f"{suite.count} example checks passed.")


if __name__ == "__main__":
    main()
