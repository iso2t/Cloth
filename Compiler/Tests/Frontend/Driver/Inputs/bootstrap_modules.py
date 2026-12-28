# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Compare separately compiled Cloth libraries, consumers and C bindings."""

import os
from pathlib import Path
import subprocess
import sys


def run(*args, env=None):
    return subprocess.run(args, capture_output=True, timeout=60, env=env)


def main():
    compiler, bootstrap, directory, stdlib, *target_args = sys.argv[1:]
    root = Path(directory)
    root.mkdir(exist_ok=True)
    fixtures = Path(__file__).parent
    native = fixtures / "native-library"
    c = fixtures / "c-interop"
    targets = {None: subprocess.check_output([compiler, "--print-target", *target_args], text=True).strip()}
    for bits in ("32", "64"):
        target = run(compiler, "--print-target", "--target-bits", bits)
        if target.returncode == 0:
            triple = target.stdout.decode().strip()
            if triple != targets[None]:
                targets[bits] = triple

    def compare(label, path, *flags, bits=None, library=None):
        options = ["--stdlib", stdlib, "--src", path, *flags]
        if library:
            options.extend(["--kind", "library", "--module-name", library])
        else:
            options.extend(["--kind", "executable"])
        triple = targets[bits]
        if bits:
            label += "-" + bits
            options.extend(["--target-bits", bits])
        else:
            options.extend(target_args)
        for kind, suffix in (("llvm-ir", "ll"), ("object", "o")):
            outputs = []
            for tag, driver in (("native", [compiler]), ("boot", [bootstrap, "--target", triple])):
                output = root / f"{label}.{tag}.{suffix}"
                result = run(*driver, *options, "--emit", kind, "-o", output)
                assert (result.returncode, result.stdout, result.stderr) == (0, b"", b""), result
                outputs.append(output.read_bytes())
            assert outputs[0] == outputs[1], (label, triple, kind)

    def source(name, text):
        path = root / f"{name}.co"
        path.write_text(text, encoding="utf-8")
        return path

    callback = source("callback", "using Arithmetic : seed; fn<int> main() { def f = seed; return f(42); }")
    intervals = source("Intervals", "using std::range; pub fn<Range<int>> interval() = std::range(12, 16, true);")
    interval_client = source("interval-client", """
        using Intervals: interval;
        pub fn<int> main() {
            int sum = 0;
            for (def n <- interval(); n += 2) sum += n;
            return sum;
        }
    """)
    geometry = fixtures / "namespace-blocks"
    # Opening the parent keeps the complete child and the extra selection.
    # A private overload is invisible when taking a callback.
    source("Core", """
        namespace outer::math {
            pub fn<int> inc(int n, int step ?: 1) = n + step;
            pub fn<int> inc(bool n) = 0;
            pub fn<int> twice(int n) = 2 * n;
            fn<int> twice(bool n) = 0;
            pub typedef<class> Cell(pub int n);
        }
    """)
    source("Extra", "namespace outer::math { pub const int BASE = 20; }")
    merged = source("merged", """
        using outer::math::Extra: BASE;
        using outer::Core;
        using namespace outer;
        using Core;
        pub fn<int> main() {
            def apply := math::twice;
            def cell := Core::outer::math::Cell::new(outer::math::BASE);
            if (!(cell is math::Cell)) return 1;
            return apply(math::inc(cell.n));
        }
    """)
    provider = source("provider", """
        pub fn<int> increment(int value) { value++; return value; }
        pub fn<usize> add(usize x, usize y ?: x) = x + y;
        pub fn<int<12>?> opt(final int<12>? value) = value;
    """)
    constants = fixtures / "constants"
    # Exercise the signed magnitude, target word size and raw UTF-8
    # encodings independently of the exported function signatures.
    values = source("values", r"""
        namespace outer {
            pub const int<97> NEG = -((1 << 80) + 42);
            pub const unsigned int<12> WRAPPED = 4095 + 2;
            pub const int QUOTIENT = (-97 / 2) - (-13 % 7);
            pub const usize BITS = usize::size * 8;
            pub const float<16> HALF = 1.000488281250000001;
            pub const float<64> ZERO = -0.0;
            pub const string TEXT = "é\0" + "😀";
            pub const bool MATCH = true || 1 / 0 == 0;
            typedef<struct> Private { pub const int HIDDEN = 42; }
        }
    """)
    for bits in targets:
        compare("values", values, library="Values", bits=bits)
        compare("namespace-blocks", geometry / "main.co", bits=bits)
        compare("namespace-api", geometry / "Geometry.co", library="Geometry", bits=bits)
        compare("namespace-client", geometry / "main.co", "--extern", f"Geometry={geometry / 'Geometry.co'}", bits=bits)
        compare("qualified-imports", fixtures / "qualified-imports/main.co", bits=bits)
        compare("import-groups", fixtures.parent / "import-groups.co", bits=bits)
        compare("variadic", fixtures / "variadic_parameters/main.co", bits=bits)
        compare("type-functions", fixtures.parent / "type-functions.co", bits=bits)
        compare("merged", merged, bits=bits)
        compare("Intervals", intervals, library="Intervals", bits=bits)
        compare("interval-client", interval_client, "--extern", f"Intervals={intervals}",
                "--record-extern-interfaces", bits=bits)
        for module, client in (("Build", "main"), ("Bounds", "ranges")):
            api = constants / f"{module}.co"
            path = constants / f"{client}.co"
            compare(module, api, library=module, bits=bits)
            compare(f"{module}-direct", path, bits=bits)
            compare(f"{module}-client", path, "--extern", f"{module}={api}",
                    "--record-extern-interfaces", bits=bits)
        # Both compilers must agree on value and reference parameters
        # and default helpers, including the caller's binding guard.
        value_api = fixtures / "value-ownership-api.co"
        compare("ValueApi", value_api, library="ValueApi", bits=bits)
        compare("value-borrows", fixtures / "value-ownership-borrows.co",
                "--extern", f"ValueApi={value_api}", "--record-extern-interfaces", bits=bits)
        compare("counter", provider, library="Counter", bits=bits)
        compare("widths", c / "integerBodies.co", library="Widths", bits=bits)
        for name, api, client in (("Arithmetic", "api", "main"), ("Geometry", "geometry", "geometry-main")):
            compare(name, native / f"{api}.co", library=name, bits=bits)
            compare(client, native / f"{client}.co", "--extern", f"{name}={native / (api + '.co')}",
                    "--record-extern-interfaces", bits=bits)

    compare("grouped", native / "grouped.co", library="Arithmetic")
    compare("shapes", source("shapes", """
        pub typedef<struct> Tag<T> { pub int code; }
        pub fn<Tag<int[0]>> zero() = {1};
        pub fn<Tag<int[]>> openSize() = {2};
        pub fn<Tag<int[2]?[12]>> matrix() = {3};
    """), library="Shapes")
    compare("callback", callback, "--extern", f"Arithmetic={native / 'api.co'}")
    compare("scoped", source("scoped", """
        pub fn<bool> enabled(bool flag) = interop<C> { return flag; };
        pub fn<char> readAt(string text, usize index) = text.charAt(index);
    """), "--c-source", c / "flags.c", library="Flags")
    compare("enum", source("enum", """
        typedef<enum> Shape { pub Point, pub Line, pub Area; }
        const int OFFSET = 39;
        fn<int> main() { int n = OFFSET; for (def shape <- Shape::values) n++; return n; }
    """))
    for name in ("inline", "inline-lines", "main", "bytes", "flags", "integers", "floats", "sizes"):
        companion = c / ("add.c" if name == "main" else name + ".c")
        flags = ["--c-source", companion] if companion.exists() else []
        compare("c-" + name, c / (name + ".co"), *flags)

    # Failed checks, C compilation and linking must leave the old output intact.
    keep = root / "keep.o"
    keep.write_bytes(b"previous")
    for code, path, flags in (
        ("C0003", provider, ["--kind", "library", "--module-name", "fn"]),
        ("C0017", provider, ["--kind", "library"]),
        ("C0017", provider, ["--kind", "library", "--module-name", "Lib", "--extern", f"Lib={native / 'api.co'}"]),
        ("C4030", source("unsupported", "pub fn<int> first(int[] a) = a[0];"), ["--kind", "library", "--module-name", "Bad"]),
        ("C3145", source("invalid", "fn<int<24>> f() = interop<C> { return 0; }; fn main() {}"), []),
        ("C4041", c / "wrong.co", []),
        ("C4041", c / "main.co", ["--c-source", c / "add.c", "--c-source", c / "add.c"]),
    ):
        if "--kind" not in flags:
            flags.extend(["--kind", "executable"])
        result = run(bootstrap, "--src", path, *flags, "--emit-object", keep)
        assert result.returncode == 1 and f"[{code}]".encode() in result.stderr, result
        assert keep.read_bytes() == b"previous"
    result = run(bootstrap, "--src", c / "wrong.co")
    assert result.returncode == 1 and b"wrong.co:5:" in result.stderr and b"C signature mismatch" in result.stderr, result
    missing = dict(os.environ, CLOTH_CLANG="cloth-test-missing-clang")
    result = run(bootstrap, "--check", c / "inline.co", env=missing)
    assert result.returncode == 1 and b"[C4041]" in result.stderr, result
    result = run(bootstrap, "--check", provider, env=missing)
    assert result.returncode == 0, result


if __name__ == "__main__":
    main()
