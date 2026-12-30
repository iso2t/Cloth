# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
"""Build the guide and the Shuttle examples as new, isolated projects."""

import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import textwrap


ROOT = Path(__file__).resolve().parents[2]


def save(path, source):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(source.rstrip() + "\n", encoding="utf-8")


class Project:
    def __init__(self, suite, name):
        self.suite = suite
        self.path = suite.work / name
        self.env = dict(os.environ, CLOTHC=str(suite.compiler),
                        CLOTH_STDLIB=str(ROOT / "Compiler/Stdlib/StandardLibrary/src"))
        self.env.pop("CLOTH_RUNTIME_DIR", None)

    def shuttle(self, *args, stdin="", output=None, status=0, error="", cwd=None):
        command = [self.suite.shuttle, *args]
        result = subprocess.run(command, cwd=cwd or self.path, input=stdin, text=True,
                                capture_output=True, env=self.env, timeout=90)
        if args[0] == "run":
            error += f"Process finished with exit code: {status}\n"
        if (result.returncode != status or result.stderr != error or
                (output is not None and result.stdout != output)):
            raise SystemExit(f"{self.suite.location()}: {shlex.join(map(str, command))}\n"
                             f"Expected status {status}, stdout {output!r}, stderr {error!r}\n"
                             f"Got status {result.returncode}, stdout {result.stdout!r}\n{result.stderr}")
        self.suite.count += 1
        return result.stdout.strip()

    def run(self, *args, **expected):
        self.shuttle("run", "--", *args, **expected)

    def write(self, filename, source):
        save(self.path / filename, source)


def guide(suite):
    def chapter(name):
        return suite.page("guide/" + name)

    book = Project(suite, "hello")
    first, = chapter("FirstProgram")
    book.shuttle("init", "hello", cwd=suite.work)
    if (book.path / "src/main.co").read_text(encoding="utf-8").strip() != first:
        raise SystemExit("guide/FirstProgram.rst: source differs from shuttle init")

    def run_hello(*args, **expected):
        # The guide stays in the parent directory until the module chapter.
        arguments = ["--", *args] if args else []
        book.shuttle("run", "hello", *arguments, cwd=suite.work, **expected)

    run_hello(output="Hello, world!\n")
    book.write("src/main.co", first.replace("world", "Ada"))
    run_hello(output="Hello, Ada!\n")

    def program(name):
        source, = chapter(name)
        book.write("src/main.co", source)
        return source

    reading = program("Values")
    run_hello(stdin="Ada\n", output="What is your name? Hello, Ada!\n")
    run_hello(stdin="\n", output="What is your name? Hello, !\n")
    book.write("src/main.co", reading.replace('?: ""', '?: "guest"'))
    run_hello(stdin="\n", output="What is your name? Hello, !\n")
    run_hello(stdin="", output="What is your name? Hello, guest!\n")
    program("Functions")
    run_hello(stdin="  \n", output="Name? Welcome, guest!\n")
    run_hello(stdin="Ada\n", output="Name? Hello, Ada!\n")
    message, silent = chapter("Decisions")
    book.write("src/main.co", message)
    run_hello(stdin="\n", output="Name? ", status=1, error="Please enter a name.\n")
    run_hello(stdin="Ada\n", output="Name? Hello, Ada!\n")
    book.write("src/main.co", silent)
    run_hello(stdin=" \n", output="Name? ", status=1)
    run_hello(stdin="Ada\n", output="Name? Hello, Ada!\n")
    program("Lists")
    run_hello(" Ada ", "", "Lin", output="1. Hello, Ada!\n2. Hello, Lin!\nGuests: 2\n")
    run_hello(output="Guests: 0\n")
    program("Records")
    run_hello("Ada", "Lin", output="1. Ada\n2. Lin\n")
    choices = program("Choices")
    run_hello("formal", "Ada", output="Welcome, Ada.\n")
    run_hello("brief", "Ada", output="Hi, Ada!\n")
    run_hello("other", "Ada", output="Hi, Ada!\n")
    run_hello("brief", output="", status=1)
    suite.test(choices.replace("Brief, Formal;", "Brief, Formal, Casual;"), reject="C3154")
    program("Classes")
    run_hello(output="1. Ada\n2. Lin\n")
    ownership = program("Ownership")
    run_hello(output="Friday\nFriday\nClosing Friday\nDone\n")
    book.write("src/main.co", ownership.replace("std::move(book)", "book"))
    run_hello(output="Friday\nFriday\nDone\nClosing Friday\n")
    reference = program("References")
    run_hello(output="1\n2\nIssued: 2\n")
    suite.test(reference.replace("nextNumber(issued)", "nextNumber(0)", 1), reject="C3146")
    book.write("src/main.co", reference.replace("int& count", "int count"))
    run_hello(output="1\n1\nIssued: 0\n")
    program("States")
    run_hello(output="true\nfalse\ntrue\n")
    guards = program("Guards")
    run_hello("Ada", "", "Lin", output="1. Ada\n2. Lin\n")
    suite.test(guards.replace("badge(count,", "badge(0,"), reject="C3157")
    present = program("Generics")
    run_hello(output="1\nAda\n")
    book.write("src/main.co", present.replace('"Ada"', '""'))
    run_hello(output="1\n\n")
    api, manifest, entry, output = chapter("Project")
    book.shuttle("init", "--module", "Badges")
    if 'include "Badges"' not in (book.path / "build.k").read_text(encoding="utf-8"):
        raise SystemExit("guide/Project.rst: shuttle init did not include Badges")
    book.write("Badges/src/api.co", api)
    book.write("build.k", manifest)
    book.write("src/main.co", entry)
    book.run(" Ada ", "", "Lin", output=output + "\n")
    book.write("Badges/src/api.co", api.replace("{number}. {name}", "{name} (guest {number})"))
    book.run(" Ada ", "", "Lin", output="Ada (guest 1)\nLin (guest 2)\nGuests: 2\n")


def projects(suite):
    def page(name):
        return suite.page("shuttle/" + name)

    project = Project(suite, "modules")
    initial, = page("Init")
    project.shuttle("init", "modules", cwd=suite.work)
    if (project.path / "build.k").read_text(encoding="utf-8").strip() != initial.replace('"hello"', '"modules"'):
        raise SystemExit("shuttle/Init.rst: manifest differs from shuttle init")
    project.run(output="Hello, world!\n")
    target, main = page("Modules")
    project.shuttle("init", "--module", "Arithmetic")
    manifest = (project.path / "build.k").read_text(encoding="utf-8")
    project.write("build.k", manifest.replace('target "executable" entry="src/main.co"', target))
    project.write("src/main.co", main)
    project.run(output="", status=42)
    viewer, = page("Manifest")
    project.write("build.k", viewer)
    project.write("src/main.co", "pub fn main() {}")
    project.run(output="")

    calculator = Project(suite, "calculator")
    manifest, console, arithmetic = page("Targets")
    calculator.write("build.k", manifest)
    calculator.write("Console/module.k", console)
    calculator.write("Arithmetic/module.k", arithmetic)
    for name in ["Console", "Arithmetic"]:
        shutil.copytree(ROOT / "examples/calculator" / name / "src", calculator.path / name / "src")
    calculator.shuttle("build", cwd=calculator.path / "Console/src")
    calculator.shuttle("build", "arithmetic-lib", cwd=calculator.path / "Console/src")
    excerpt, = suite.page("../examples/calculator/README")
    entry = (calculator.path / "Console/src/main.co").read_text(encoding="utf-8")
    if textwrap.indent(excerpt, "    ") not in entry:
        raise SystemExit(f"{suite.location()}: match differs from the calculator source")
    calculator.run("6", "*", "7", output="42\n")
    calculator.run("6", "/", "0", status=1, output="Cannot divide by zero.\n")
    calculator.run("6", "?", "7", status=2, output="Usage: calculator <integer> <+|-|*|/> <integer>\n")

    manifest, main = page("Dependencies")
    consumer = Project(suite, "consumer")
    consumer.write("build.k", manifest)
    consumer.write("src/main.co", main)
    consumer.run(status=42, output="")
    consumer.write("build.k", manifest.replace('path="../calculator"', 'path="../calculator" prebuilt=#true'))
    consumer.run(status=42, output="")


def shipped(suite):
    """Build the remaining projects described by the examples README."""
    suite.code("../examples/README", "text")
    for name in ("class-headers", "current-time"):
        project = Project(suite, name)
        root = ROOT / "examples" / name
        shutil.copytree(root / "src", project.path / "src")
        shutil.copyfile(root / "build.k", project.path / "build.k")
        if name == "class-headers":
            project.run(output="5 minutes\n10 minutes\n")
        elif not re.fullmatch(r"(?:[01]\d|2[0-3]):[0-5]\d:[0-5]\d UTC", project.shuttle("run")):
            raise SystemExit(f"{suite.location()}: expected a UTC time of day")


def native(suite):
    manifest, = suite.page("shuttle/C")
    answer = Project(suite, "answer")
    answer.write("build.k", manifest)
    binding, _ = suite.page("language/interop/Declarations")
    answer.write("src/main.co", binding)
    answer.write("vendor/include/add.h", "int add_one(int n);")
    answer.write("vendor/add.c", "int add_one(int n) { return n + 1; }")
    answer.run(output="", status=42)

    module, api = suite.page("shuttle/Archives")
    meter = Project(suite, "archives")
    meter.write("build.k", """project "reading" {
        include "Meter"
        target "executable" entry="src/main.co" {
            uses "Meter"
        }
    }""")
    meter.write("src/main.co", "using Meter: reading;\npub fn<int> main() = reading();")
    meter.write("Meter/module.k", module)
    meter.write("Meter/src/api.co", api)
    meter.write("Meter/vendor/include/meter.h", "int reading(void);")
    meter.write("Meter/vendor/meter.c", "int reading(void) { return 42; }")
    vendor = meter.path / "Meter/vendor"
    subprocess.run([*shlex.split(os.environ.get("CC", "cc")), "-c", "meter.c", "-o", "meter.o"],
                   check=True, cwd=vendor)
    subprocess.run(["ar", "rcs", "libmeter.a", "meter.o"], check=True, cwd=vendor)
    meter.run(output="", status=42)

    provider = Project(suite, "meter")
    client = Project(suite, "reader")
    manifest, main, select = suite.page("shuttle/Bindings")
    header, = suite.code("shuttle/Bindings", "c")
    provider.write("build.k", manifest)
    provider.write("vendor headers/meter.h", header)
    client.write("build.k", """project "read" {
        dependency "MeterRaw" path="../meter"
        target "executable" entry="src/main.co" {
            uses "MeterRaw"
        }
    }""")
    client.write("src/main.co", main)
    client.run(output="", status=42)
    provider.write("build.k", manifest.replace('select "meter_status"', select))
    provider.write("vendor headers/meter.h", header + """
        static inline unsigned int meter_checksum(const unsigned char *data, size_t length, unsigned int seed) {
            return seed + (length ? data[0] : 0);
        }""")
    client.write("src/main.co", """using MeterRaw: checksum;
        pub fn<int> main() = checksum([40], 2) -> int;""")
    client.run(output="", status=42)
