# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Check the borrow ABI, rejected escapes and runtime invalidation."""

from pathlib import Path
import subprocess
import sys
import tempfile


FIXTURES = Path(__file__).parent / "storage_refs"
PROGRAMS = ("references", "pointers", "pointer_parameters", "nullable_pointers", "aliasing", "pointer_results",
            "fixed_array_borrows", "fixed_array_field_borrows", "fixed_struct_field_borrows", "array_borrows",
            "reference_results", "reference_result_writes", "constrained_borrows", "nullable_storage",
            "fixed_matrix_borrows", "fixed_row_cell_borrows", "read_only_pointers", "read_only_references",
            "class_borrows", "nested_borrows", "repeated_borrows", "class-header-fields")
LIBRARIES = {
    "helpers": ("references",),
    "pointer_helpers": ("pointer_parameters",),
    "nullable_pointer_helpers": ("nullable_pointers",),
    "nullable_storage_helpers": ("nullable_storage",),
    "read_only_helpers": ("read_only_references",),
    "read_only_pointer_helpers": ("read_only_pointers",),
    "pointer_results_api": ("pointer_results", "repeated_borrows"),
    "reference_results_api": ("reference_results", "reference_result_writes", "fixed_array_borrows",
                              "fixed_array_field_borrows", "fixed_struct_field_borrows",
                              "fixed_matrix_borrows", "fixed_row_cell_borrows"),
    "constrained_borrows_api": ("constrained_borrows",),
    "Contracts": ("caller",),
}
# Include a later declaration, two interchangeable parameter types, and
# defaults whose origin depends on which arguments the caller supplied.
CONTRACTS = """
pub fn<int*> viaNamed(int* left, int* right) = pick(second = left, first = right);
pub fn<int*> viaDefault(int* original, int* spare) = chain(original);
pub fn<int*> viaOverride(int* original, int* spare) = chain(original, spare);
pub fn<int*> chain(int* a, int* b ?: a, int* c ?: b) = c;
pub fn<int*> pick(int* first, int* second) = second;
pub fn<int*?> absent(int*? p ?: null) = null;
pub fn<int&> refAgain(int& left, int& right) = refPick(right, left);
pub fn<int&> refPick(int& left, int& right) = right;
pub fn<int> through(final int& n, const int* view ?: &n) = *view;
pub fn<int> nested(final const int* const* slot) = **slot;
pub fn write(int* const* slot) { **slot = 42; }
pub fn set(int& slot, int value) { slot = value; }
pub fn<int*> saved(int* p) {
    int n = 1;
    def q = p;
    return pick(second = q, first = if (true) { q = &n; p; } else p);
}
"""
CALLER = """
using Contracts: viaNamed, viaDefault, viaOverride, chain, pick, absent, refAgain, refPick, through, nested, write, set;
pub fn<int> main(string[] args) {
    int bounded |0..=42| = 40;
    def target := &bounded;
    int other = 0;
    def spare := &other;
    write(&spare);
    bounded += 2;
    if (*target != 42 || other != 42) return 3;
    if (args::size != 0) {
        bounded = 40;
        def selected = &bounded;
        if (args[0] == "redirect") {
            set(*selected, if (true) { selected = &other; 42; } else 0);
            bounded++;
        } else if (args[0] == "merged") {
            if (args::size == 2) selected = &other;
            int& alias = *selected;
            alias = 42;
            bounded++;
        } else {
            write(&target);
            bounded++;
        }
        return 4;
    }
    int a = 1;
    int b = 36;
    *viaNamed(&a, &b) += 2;
    *viaDefault(&a, &b) += 1;
    *viaOverride(&a, &b) += 2;
    refAgain(a, b)++;
    refPick(a, b)--;
    if (absent() != null || absent(&b) != null) return 2;
    const int* p := &b;
    return through(a) + nested(&p);
}
"""
MODES = {
    "caller": "nested-write redirect merged",
    "pointer_results": "array owner",
    "reference_results": "constraint array field default-value default-alias",
    "reference_result_writes": "constraint assign increment decrement redirect-constraint array field operator-owner default argument",
    "constrained_borrows": ("reset reference-compound reference-step pointer-compound pointer-step returned chain "
                            "group-first group-last direct-after-call direct-after-join direct-after-deferred loop captured wide nan"),
    "array_borrows": "reserve append remove insert clear replace later rhs compound index field bounds owner",
    "nested_borrows": "outer middle inner shift index argument rhs group result",
    "repeated_borrows": "reuse registry parent owner",
    "fixed_array_borrows": "past-end negative empty",
    "fixed_array_field_borrows": "past-end negative empty",
    "fixed_struct_field_borrows": "past-end negative empty",
    "fixed_row_cell_borrows": "row-negative row-past-end row-empty cell-negative cell-past-end cell-empty",
    "fixed_matrix_borrows": "row-negative row-past-end col-negative col-past-end empty-rows empty-cols middle-past-end",
}
REJECT = (
    ("C4030", "pub typedef<class> Box {} pub fn<Box*> hold(Box* p) = p;"),
    ("C3003", "fn f(int& n, int* p ?: &n) {}"),
    ("C3147", "fn<int*> first(int* p) = second(p); fn<int*> second(int* p) = first(p);"),
    ("C3147", "fn f(int* x, int* y, bool b, int* p ?: if (b) x else y) {}"),
    ("C3147", "fn<int*> pick(int* left, int* right) = right; "
              "fn<int*> f(int* p) { int n = 1; return pick(p, &n); }"),
    ("C3147", "fn<int*> chain(int* a, int* b ?: a, int* c ?: b) = c; "
              "fn<int*> f(int* p) { int n = 1; return chain(p, &n); }"),
    ("C3147", "fn<int*> take(int* p, int* other) = p; "
              "fn<int*> f(int* p) { int n = 1; def q = &n; return take(q, if (true) { q = p; p; } else p); }"),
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

    (root / "Contracts.co").write_text(CONTRACTS, encoding="utf-8")
    (root / "caller.co").write_text(CALLER, encoding="utf-8")

    def exercise(name, *objects):
        exe = root / "test.exe"
        subprocess.run([cc, *objects, *runtime, "-lm", "-o", exe], check=True, timeout=60)
        expected = {"references": 3, "pointers": 16, "reference_results": 12,
                    "reference_result_writes": 12}.get(name, 42)
        outcome = run(exe)
        assert outcome == (expected, b"", b""), (objects, outcome)
        results = []
        for mode in MODES.get(name, "").split():
            outcome = run(exe, mode)
            if mode.startswith("default") or (name == "reference_result_writes" and mode == "argument"):
                assert outcome[0] == (24 if mode == "argument" else 23), (objects, mode, outcome)
            else:
                assert outcome[0] == 1 and b"Cloth runtime error:" in outcome[2], (objects, mode, outcome)
            results.append(outcome)
        return results

    host = subprocess.check_output([compiler, "--print-target"])
    for width in ([], ["--target-bits", "32"], ["--target-bits", "64"]):
        rc, target, _ = run(compiler, "--print-target", *width)
        if width and (rc or target == host):
            continue

        def build(name, library=False, dependency=None):
            if name in ("Contracts", "caller"):
                path = root / f"{name}.co"
            elif name == "class-header-fields":
                path = FIXTURES.parents[1] / f"{name}.co"
            else:
                path = FIXTURES / f"{name}.co"
            flags = ["--stdlib", stdlib, "--src", path, *width]
            if library:
                flags.extend(["--kind", "library", "--module-name", name])
            else:
                flags.extend(["--kind", "executable"])
            if dependency:
                flags.extend(["--extern", f"{dependency}={path.with_name(dependency + '.co')}",
                              "--record-extern-interfaces"])
            for kind, suffix in (("llvm-ir", "ll"), ("object", "o")):
                outputs = []
                for tag, driver in enumerate(drivers):
                    output = root / f"{name}.{tag}.{suffix}"
                    extra = ["--target", target.decode().strip()] if tag else []
                    subprocess.run([driver, *extra, *flags, "--emit", kind, "-o", output], check=True, timeout=60)
                    outputs.append(output)
                assert outputs[0].read_bytes() == outputs[1].read_bytes(), (name, dependency, target, kind)
            return outputs

        for name in PROGRAMS:
            native, boot = build(name)
            if not width:
                assert exercise(name, native) == exercise(name, boot), name

        # Object equality checks the interface records. Cross-link in both
        # directions to exercise the descriptor layout and runtime guards.
        for library, clients in LIBRARIES.items():
            native_lib, boot_lib = build(library, library=True)
            for name in clients:
                native, boot = build(name, dependency=library)
                if not width:
                    assert exercise(name, native, boot_lib) == exercise(name, boot, native_lib), (library, name)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        check(Path(tmp), *sys.argv[1:])
