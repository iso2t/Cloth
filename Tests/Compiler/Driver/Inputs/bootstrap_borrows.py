# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Check the borrow ABI, rejected escapes and runtime invalidation."""

from pathlib import Path
import subprocess
import sys
import tempfile


FIXTURES = Path(__file__).parent / "storage_refs"
EXACT = ("references", "pointers", "pointer_parameters", "nullable_pointers", "aliasing", "pointer_results",
         "fixed_array_borrows", "fixed_array_field_borrows", "fixed_struct_field_borrows")
MODES = {
    "pointer_results": "array owner",
    "reference_results": "constraint array field default-value default-alias",
    "reference_result_writes": "constraint assign increment decrement redirect-constraint array field operator-owner default argument",
    "constrained_borrows": ("reset reference-compound reference-step pointer-compound pointer-step returned chain "
                            "group-first group-last direct-after-call direct-after-join direct-after-deferred loop captured wide nan"),
    "array_borrows": "reserve append remove insert clear replace later rhs index field bounds owner",
    "fixed_array_borrows": "past-end negative empty",
    "fixed_array_field_borrows": "past-end negative empty",
    "fixed_struct_field_borrows": "past-end negative empty",
    "fixed_row_cell_borrows": "row-negative row-past-end row-empty cell-negative cell-past-end cell-empty",
    "fixed_matrix_borrows": "row-negative row-past-end col-negative col-past-end empty-rows empty-cols middle-past-end",
}
REJECT = (
    ("C3146", "fn f(int*& p) {}"),
    ("C3146", "fn f(int& n ?: 3) {}"),
    ("C3146", "fn f(string& n) {}"),
    ("C3146", "fn f(int[]& n) {}"),
    ("C3146", "fn f<T>(T* p) {}"),
    ("C3146", "fn f(int* p) = interop<C> { };"),
    ("C3147", "fn<int*&> f(final int*& p) = p;"),
    ("C3147", "fn<int*> f<T>(int* p, T t) = p;"),
    ("C3147", "fn<int*> f(int* p, bool b) { int n = 1; def q = &n; if (b) q = p; return q; }"),
    ("C3147", "fn<int*> f() { int n = 1; return &n; }"),
    ("C3147", "fn<int&> f(int n) = n;"),
    ("C3146", "fn<int&> f() = 3;"),
    ("C3147", "fn f() { int*? p = null; if (true) { int n = 8; p = &n; } }"),
    ("C3147", "fn<int*> f(bool b, int* p, int* q) = if (b) p else q;"),
    ("C3147", "fn<int&> f(int& n, int& m) { if (true) return n; return m; }"),
    ("C3002", "fn f() { int n = 1; const int* p = &n; *p = 2; }"),
    ("C3003", "fn f() { int n = 1; const int* p = &n; int* q = p; }"),
    ("C3147", "fn f() { int n = 1; def p = &n; if (true) { int i = 2; def pp = &p; *pp = &i; } }"),
    ("C3146", "fn bump(int& n) {} fn f() { int n := 2; bump(n); }"),
    ("C3147", "fn f() { int n = 8; int* p = &n; int*& r = p; if (true) { int i = 2; r = &i; } }"),
    ("C3147", "fn<int*> f(int n) { int* p = &n; return p; }"),
    ("C3147", "fn<int*> f(bool flag, int* p) { int n = 42; if (flag) p = &n; return p; }"),
    ("C3146", "fn bump(int& n) {} fn f() { int? n = 2; bump(n); }"),
    ("C3147", "fn f() { int n = 2; def p = &n; def arr = [p]; }"),
)


def run(*args):
    proc = subprocess.run(args, capture_output=True, timeout=30)
    return proc.returncode, proc.stdout, proc.stderr


def check(root, compiler, bootstrap, stdlib, cc, *runtime):
    drivers = (compiler, bootstrap)
    source = root / "reject.co"
    output = root / "prior.o"
    output.write_bytes(b"prior")
    for code, text in REJECT:
        source.write_text(text, encoding="utf-8")
        for driver in drivers:
            rc, out, err = run(driver, "--src", source, "--module-name", "Invalid", "--emit-object", output)
            assert rc == 1 and not out and f"[{code}]".encode() in err, (driver, text, err)
            assert output.read_bytes() == b"prior"

    host = subprocess.check_output([compiler, "--print-target"])
    for width in ([], ["--target-bits", "32"], ["--target-bits", "64"]):
        rc, target, _ = run(compiler, "--print-target", *width)
        if width and (rc or target == host):
            continue
        for name in (*EXACT, "nullable_storage", "array_borrows", "fixed_matrix_borrows", "fixed_row_cell_borrows",
                     "read_only_pointers", "read_only_references", "reference_results", "reference_result_writes",
                     "constrained_borrows", "class-header-fields"):
            path = FIXTURES / f"{name}.co" if name != "class-header-fields" else FIXTURES.parents[1] / f"{name}.co"
            outputs = []
            for tag, driver in enumerate(drivers):
                flags = [driver, "--stdlib", stdlib, "--kind", "executable", "--src", path, *width]
                if tag:
                    flags.extend(["--target", target.decode().strip()])
                result = []
                for kind in ("llvm-ir", "object"):
                    artifact = root / (f"{tag}.o" if kind == "object" else f"{tag}.ll")
                    subprocess.run([*flags, "--emit", kind, "-o", artifact], check=True, timeout=60)
                    if name in EXACT:
                        result.append(artifact.read_bytes())
                if not width:
                    exe = root / f"{tag}.exe"
                    subprocess.run([cc, artifact, *runtime, "-lm", "-o", exe], check=True, timeout=60)
                    expected = {"references": 3, "pointers": 16, "reference_results": 12,
                                "reference_result_writes": 12}.get(name, 42)
                    assert run(exe) == (expected, b"", b""), (driver, name)
                    for mode in MODES.get(name, "").split():
                        outcome = run(exe, mode)
                        if mode.startswith("default") or mode == "argument":
                            assert outcome[0] == (24 if mode == "argument" else 23), (driver, mode, outcome)
                        else:
                            assert outcome[0] == 1 and b"Cloth runtime error:" in outcome[2], (driver, name, mode, outcome)
                        result.append(outcome)
                outputs.append(result)
            assert outputs[0] == outputs[1], (name, target)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        check(Path(tmp), *sys.argv[1:])
