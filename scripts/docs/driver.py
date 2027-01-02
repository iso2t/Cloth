# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
"""Check the driver's output, examples of rejected code and native artifacts."""

from pathlib import Path
import shlex
import subprocess

import api


ROOT = Path(__file__).resolve().parents[2]


def examples(suite):
    def page(topic):
        return suite.page("compiler/driver/" + topic)

    entry, = page("EntryPoint")
    suite.test(entry, args=["first", "second"], status=2)
    suite.test(entry)
    page("Support")
    lifetime = ROOT / "Compiler/Tests/Frontend/Driver/Inputs/class-lifetime.co"
    suite.test(lifetime.read_text(encoding="utf-8"), output="7\n8\n9\n10\n42\n11\n", status=42)
    suite.page("language/ownership/Destruction")
    suite.test("typedef<class> C { ~C { self::delete; } }", reject="C3043")
    example, symbols, tree, source, summary, public = page("Inspection")
    library = suite.work / "ownership.co"
    library.write_text(source + "\n", encoding="utf-8")
    suite.run([suite.compiler, "--print-ownership", "--src", library], output=summary + "\n")
    if api.ownership(suite.compiler, library) != public:
        raise SystemExit(f"{suite.location()}: unexpected public ownership notes")
    square = suite.work / "square.co"
    square.write_text(example + "\n", encoding="utf-8")
    for flag, expected in [("-P", tree), ("-S", symbols), ("--symbols", symbols),
                           ("--check", ""), ("-C", "")]:
        suite.run([suite.compiler, flag, "--src", square], output=expected + "\n" if expected else "")
    bad, good, report, precondition, invariant = page("Diagnostics")
    suite.test(bad, reject="C3065")
    suite.test(good + "\npub fn main() { run(); }")
    suite.test(precondition, reject="C3157")
    suite.test(invariant, reject="C3159")
    source = 'using fs = std::paths: Path;\n\nfn<fs::Path> root() = fs::pathOf("routes");\n'
    (suite.work / "main.co").write_text(source, encoding="utf-8")
    result = subprocess.run([suite.compiler, "--src", "main.co"], text=True, cwd=suite.work,
                            capture_output=True, timeout=60)
    if (result.returncode != 1 or result.stdout or
            "\n".join(line.rstrip() for line in result.stderr.splitlines()) != report):
        raise SystemExit(f"{suite.location()}: unexpected import diagnostic\n{result.stderr}")
    suite.count += 1


def commands(suite):
    """Run the reviewed POSIX driver recipes with a temporary build directory."""
    root = suite.work / "checkout"
    build = root / "build"
    build.mkdir(parents=True)
    (root / "Compiler").symlink_to(ROOT / "Compiler", target_is_directory=True)
    (build / "cloth").symlink_to(suite.compiler)
    (build / "lib").symlink_to(suite.compiler.parent / "lib", target_is_directory=True)
    helper, main = suite.page("compiler/driver/Linking")
    (build / "helpers.co").write_text(helper + "\n", encoding="utf-8")
    (build / "main.co").write_text(main + "\n", encoding="utf-8")

    def recipes(topic):
        return suite.code("compiler/driver/" + topic, "sh")

    def shell(script, **expected):
        suite.run(["sh", "-ec", script], cwd=root, **expected)

    link, console = recipes("Linking")
    shell(link)
    suite.run([build / "main"], status=42)
    shell(console, output="Hello, world!\n")
    assembly, ir = recipes("Output")
    shell(assembly)
    shell(ir)
    native, borrowed = recipes("Libraries")
    shell(native)
    suite.run([build / "answer"], status=42)
    shell(borrowed, status=42)
    binding, = recipes("C")
    shell(binding, status=42)

    add, _, _ = suite.page("language/interop/Assembly")
    assemble, = recipes("Assembly")
    if suite.target.startswith(("x86_64-", "amd64-")) and "linux" in suite.target:
        (root / "add.co").write_text(add + "\n", encoding="utf-8")
        shell(assemble, status=42)

    diagnostic, = recipes("Diagnostics")
    suite.run([suite.compiler, *shlex.split(diagnostic)[1:]], cwd=root, diagnostic="C3065", status=1)
    pipeline, = suite.code("internals/backend/Pipelines", "sh")
    shell(pipeline.replace("cloth --kind", "build/cloth --kind"))
    if "@cloth.order" not in (build / "pipeline.ll").read_text(encoding="utf-8"):
        raise SystemExit(f"{suite.location()}: expected the order function in the emitted IR")

    inspect, = suite.code("internals/frontend/Source", "sh")
    for command, status, expected in zip(inspect.splitlines(), (2, 0, 0),
                                         ("?:=", "BindingTarget: bonus", "velocity() -> int, int"),
                                         strict=True):
        result = subprocess.run([suite.compiler, *shlex.split(command)[1:]], cwd=root,
                                text=True, capture_output=True, timeout=60)
        if result.returncode != status or expected not in result.stdout or result.stderr:
            raise SystemExit(f"{suite.location()}: {command} did not produce {expected}\n{result.stderr}")
        suite.count += 1
    consumer, = suite.page("contributing/StandardLibrary")
    _, collections, check = suite.code("contributing/StandardLibrary", "sh")
    (build / "check.co").write_text(consumer + "\n", encoding="utf-8")
    shell(check)
    shell(collections)
    suite.run([build / "collections"], status=42, output="40\n2\n")
