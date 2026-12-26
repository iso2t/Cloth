# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Check collection separately, then compare semantic checks with the native driver."""

import subprocess
import sys
from pathlib import Path
from tempfile import TemporaryDirectory


def run(program, *args):
    result = subprocess.run([program, *args], capture_output=True, timeout=120)
    return result.returncode, result.stdout, result.stderr


def check_sources(compiler, bootstrap, root, stdlib):
    path = root / "main.co"

    def write(text):
        path.write_bytes(text.encode())

    def compare(text, code=None, *, exact=True, library=None):
        write(text)
        args = ("--src", path)
        expected = run(compiler, "--stdlib", library, *args) if library else run(compiler, *args)
        actual = run(bootstrap, "--check", "--stdlib", library or root, *args)
        if not code:
            assert expected == actual == (0, b"", b""), (text, expected, actual)
            return
        for result in (expected, actual):
            assert result[:2] == (1, b"") and result[2].startswith(f"[{code}]".encode()), (text, result)
        if exact:
            assert expected == actual, (text, expected, actual)
        else:
            assert expected[2].splitlines()[0] == actual[2].splitlines()[0], (text, expected, actual)

    compare("fn f() { 1 is void; }", "C3029")
    compare("fn f() { null is int; }", "C3061")
    compare('using std::system; fn f(int a, int b) {} fn g() { f(std::exit(0), "later"); }',
            "C3024", library=stdlib)
    compare("using std::system; fn f(int& n) {} fn g() { f(std::exit(0)); }", "C3146", library=stdlib)
    compare("typedef<enum> Mode { pub On; } fn f() { Mode.On::ordinal; }", "C3043")
    compare("fn f() { int::type::name; }", "C3043")

    # Neither the missing dependency nor the unresolved call affects collection.
    write("""\
using missing: name;
namespace outer::inner {
    pub {
        fn<int> read(int n) = missing();
        fn<bool> read(bool n) = n;
        typedef<class> Box(pub int n) {
            def<int> extra = 2;
            pub mt<int> get() = n;
            default state<void> Idle;
        }
    }
    typedef<enum> Flag(pub int code) { pub { Off(0), On(1); } }
}
""")
    status, output, errors = run(bootstrap, "-S", path)
    assert status == 0 and not errors, errors
    assert output.decode().splitlines() == """\
Symbols: main
  public Namespace outer [2:11-2:16]
    public Namespace inner [2:18-2:23]
      public Function read(int n) -> int [4:17-4:21]
      public Function read(bool n) -> bool [5:18-5:22]
      public Type Box [6:24-6:27]
        public Constructor Box(int n) (primary) [6:24-6:27]
        public Field n: int (field 0) [6:36-6:37]
        private Field extra: int (field 1) [7:22-7:27]
        public Method get() -> int [8:25-8:28]
        private State Idle [9:33-9:37]
      private Type Flag [12:19-12:23]
        public Field code: int [12:32-12:36]
        public EnumCase Off (case 0) [12:46-12:49]
        public EnumCase On (case 1) [12:54-12:56]""".splitlines(), output
    duplicate = "fn f(int a) {} fn f(int b) {}"
    write(duplicate)
    assert run(bootstrap, "--symbols", "--src", path)[1].count(b"Function f(") == 2
    compare(duplicate, "C3019")
    compare("typedef<struct> é; typedef<struct> e\u0301;", "C3140")
    assert run(bootstrap, "-S", path) == run(compiler, "--src", path)

    for text in (
        "fn<int> f() = other(n=2); fn<int> other(int n ?: 1) = n;",
        "fn<int> f(int n) = n; fn<bool> f(bool b) = b; fn<bool> g() = f(true);",
        "fn f(){ int n = 3; if (true) {int n = 4;} }",
        "fn<int> f(int? n) {if (n == null) return 0; return n + 1;}",
        "fn<int> f(int?[] a){ if (a[0] == null) return 0; return a[0]; }",
        "fn f(){ int[3]?[2] rows = [null, [0,1], null]; }",
        "typedef<interface> I {pub mt<int> f();} typedef<class> C : I {pub mt<int> f() = 1;}",
        "fn<int,bool> pair() = 42, true; fn<int> f(){int n, bool yes = pair(); return if (yes) n else 0;}",
        "fn<int> f(){int? n = 3; int a, int b = {n = null; return 1, 2;}; return n + 39;}",
        "fn<T> id<T>(T n) = n; fn<int<64>> f() = id<int<64>>(3000000000);",
        "typedef<enum> E(pub int n = 2) {pub A, pub B(3);} fn<int> f() = E.B.n;",
        "typedef<class> Box(pub int n) { pub mt<int> get() = n; } "
        "fn<int> f(){ def box = Box::new(3); int n = box.get(); return n; }",
    ):
        compare(text)

    # A loop header must consider writes from the next iteration. A
    # shadowing declaration or a one-shot do body retains the outer proof.
    compare("fn f(bool b) { int? x = 1; while (b) { int n = x + 1; x = null; } }", "C3062")
    compare("fn f(bool b) { int? x = 1; while (b) { int? x = null; x = null; } int n = x + 1; }")
    compare("fn f() { int? x = 1; do { int n = x + 1; x = null; break; } while (true); }")
    compare("fn f(bool b) { int? x = 1; while (x != null && b) { int n = x + 1; x = null; } }")
    compare("fn f(int?[] values) { for (int? n <- values) |n != null| { int value = n; } }")
    compare("fn f(int n) { while (true) |n| break; }", "C3014")
    compare("fn<int> f(bool ready) { do |ready| return 1; while (false); }", "C3033")
    compare("fn<int> f(int? x) { return 0 |x == null|; return x; }")
    compare("fn<int> f(bool ready) { return 1 |ready|; }", "C3033")
    compare("fn f() { while (true) break |1|; }", "C3014")
    compare("fn f() { continue |false|; }", "C3069")
    compare("fn f(int? n) { int x = 0; x += n |n != null|; }")
    compare("fn f(int n) { int x = 0; x++ |n|; }", "C3014")
    compare("fn<int> f(bool clear) { int? x = 1; x = null |clear|; return x; }", "C3032")
    compare("fn<int> unwrap(int? n) |n != null| = n;")
    compare("fn<int> read(int? n)|n != null,n > 0|=n; fn g() { read(0); }", "C3157")
    compare("typedef<struct> S |n > 0, n < 10| { pub int n; } fn f() { S s = {10}; }", "C3159")
    compare("fn f(int? n) { int x = 0; x += n |n != null, n > 0|; }")
    compare("fn f(int n) { return |true, n|; }", "C3014")
    compare("fn f(int n) |n| {}", "C3014")
    compare("typedef<class> C(int n) |n > 0|; fn f(int x) { def c = C::new(x); }")
    compare("typedef<struct> S |n| { int n; }", "C3014")
    compare("typedef<class> C |ok()| { mt<bool> ok() = true; }", "C3158")
    compare("typedef<struct> S |n > 0| { pub int n; } fn f() { S s = {0}; }", "C3159")
    compare("fn f(int n) |n > 0| {} fn g() { f(0); }", "C3157")
    compare("typedef<interface> I { pub mt f(int n); } "
            "typedef<class> C : I { pub mt f(int n) |n > 0| {} }", "C3156")
    compare("typedef<class> C(pub def<int?> x) { pub C() : (42) {} } fn clear(C c) { c.x = null; } "
            "fn<int> f(C c) { c.x = 4; clear(c); return c.x + 1; }", "C3062")

    # A copied handle keeps its instance. Diagnose the access and all
    # deletion sites only if every path that reaches it deleted the object.
    item = """\
using std::collections;
using std::memory;
typedef<class> Item(pub def<int> value) {
    pub mt<int> get() = value;
    pub mt<int> plus(int n) = value + n;
}
fn<int> read(Item firstOwner, Item secondOwner, bool flag) {
    def item = firstOwner;
    def other = secondOwner;
    def list := std::OwningList<Item>::new;
    def second := std::OwningList<Item>::new;
    list.append(std::move(firstOwner));
    second.append(std::move(secondOwner));
"""
    for body in (
        "list.clear(); def copy = (item); return (copy).value;",
        "def a, b = item, other; a, b = b, a; list.clear(); return b.get();",
        "def a, b = item; list.clear(); return b.value;",
        "Item? alias = item; list.clear(); return alias?.value ?: 0;",
        "def a = item; def b = other; if (flag) b = a; else b = item; list.clear(); return b.value;",
        "def a = if (flag) item else item; list.clear(); a.value = 1; return 0;",
        "if (flag) return 1; else list.clear(); return item.value;",
        "do { list.clear(); break; } while (true); return item.value;",
        "int destroy = { list.clear(); return 0; }; destroy; return item.value;",
        "Item a, Item b = { return item, other; }; second.clear(); return other.value;",
        "def p = &item.value; def old = item; item = other; list.clear(); return *p;",
        "int& n = item.value; list.clear(); n = 1; return 0;",
        "list.clear(); if (item == other) return 0; return 1;",
        "return item.plus(if (true) { list.clear(); item = other; 1; } else 0);",
        "item.value = if (true) { list.clear(); 1; } else 0; return 0;",
    ):
        compare(item + body + "\n}", "C3092", library=stdlib)
    branches = item + """\
    if (flag) list.clear();
    else if (other.value == 1) list.clear();
    else list.clear();
    return item.value;
}
"""
    compare(branches.replace("\n", "\r\n"), "C3092", library=stdlib)
    for body in (
        "list.clear(); def copy = item; if (copy === item) return 1; return 0;",
        "def alias = item; list.clear(); alias = other; return alias.value;",
        "def alias = item; if (flag) alias = other; list.clear(); return alias.value;",
        "if (flag) { list.clear(); return 1; } return item.value;",
        "if (false == 1) list.clear(); return item.value;",
        "list.clear(); if (false && item.value == 1) return 1; return 0;",
        "list.clear(); int? n = 1; return n ?: item.value;",
        "Item a, Item b = { return item, other; }; second.clear(); return item.value;",
        "def p = &item.value; p = &other.value; list.clear(); return *p;",
        "int destroy = { list.clear(); return 0; }; return item.value;",
        "item.value = if (true) { second.clear(); item = other; 1; } else 0; return 0;",
    ):
        compare(item + body + "\n}", library=stdlib)

    compare("typedef<class> C(pub int n) { ~C { def copy = self.n; } }")
    compare("typedef<class> C(pub int n) { ~C { def alias = self; def copy = alias.n; } }", "C3092")
    compare("typedef<class> C { ~C { self::delete; } }", "C2014")
    for declaration, use in (
        ("pub operator +=(int n) {}", "c += 1;"),
        ("pub operator<bool> &&() = true;", "bool b = true && c;"),
        ("pub state<int> ::read(); pub state<int> On { mt<int> read() = state; }", "c::read();"),
    ):
        compare("using std::collections; using std::memory; typedef<class> C { " + declaration + " } "
                "fn f(C owner) { def c = owner; def list := std::OwningList<C>::new; "
                "list.append(std::move(owner)); list.clear(); " + use + " }",
                "C3092", library=stdlib)
    meter = "typedef<class> Meter { pub state<int> Loaded { pub mt<int> read() = state; } } "
    compare(meter + "fn f(Meter? m) { m -> Loaded(1) |m != null|; m::Loaded::read() |m != null && m is Loaded|; }")
    compare(meter + "fn f(Meter m) { m <- Loaded |1|; }", "C3014")
    compare(meter + "fn f(Meter m) { m -> Loaded(false) |false|; }", "C3129")
    compare("fn f(int n) { n -> int |true|; }", "C3128")
    compare("using std::console; using std::collections; using std::memory; typedef<class> C {} "
            "fn f(C owner) { def c = owner; def list := std::OwningList<C>::new; "
            "list.append(std::move(owner)); list.clear(); std::print(c); }",
            "C3092", library=stdlib)

    # Match the acquisition label as well as the invalid operation. A
    # definite owner can survive a join without a single acquisition site.
    owning = """\
using std::collections;
using std::memory;
using namespace std;
fn opaque(OwningList<Object> list) { list.removeAt(0); }
fn test(OwningList<Object> list, OwningList<Object> other, Object owner, bool flag, usize index) {
    def item := owner;
"""
    for body in (
        "list.append(owner);",
        "list.append(value = item);",
        "def alias = item;\n(list).append(move(owner));\nother.append(alias);",
        "list.append(value = move(owner)); other.append(item);",
        "list.append(move(list));",
        "def alias := other; list.append(move(other)); alias.append(move(list));",
        "if (flag) list.append(move(owner)); else other.append(move(owner)); list.append(item);",
        "list.clear(); list.append(move(owner)); other.append(list.get(0));",
        "other.append(list[index]);",
        "for (def held <- list) other.append(held);",
        "list.clear(); list.append(move(owner)); other.append(list.removeAt(0)); list.append(item);",
        "def a = OwningList<Object>::new; def b = OwningList<Object>::new; "
        "a.append(move(owner)); b.clear(); b.append(item);",
        "OwningList<Object>? target = list; target?.append(move(owner)); other.append(item);",
    ):
        compare(owning + body + "\n}", "C3138", library=stdlib)
    for body in (
        "other.append(move(owner)); other.clear(); list.append((item));",
        "list.append(move(owner)); list.clear(); other.append(item);",
        "def inner = OwningList<Object>::new; def outer = OwningList<Object>::new; "
        "def alias := inner; outer.append(move(inner)); alias.append(move(owner)); outer.clear(); list.append(item);",
    ):
        compare(owning + body + "\n}", "C3092", library=stdlib)
    # Losing knowledge of the order never turns a visitor into an owner.
    for body in (
        "list.append(move(owner)); list.removeAt(index); other.append(item);",
        "list.append(move(owner)); if (flag) list.removeAt(0); other.append(item);",
        "list.append(move(owner)); opaque(list); other.append(item);",
        "Object? alias = item; list.append(move(owner)); alias = null; if (alias != null) other.append(alias);",
        "for (def held <- list) { list.removeAt(0); other.append(held); }",
        "OwningList<Object>? target = if (flag) list else null; target?.append(move(owner)); other.append(item);",
    ):
        compare(owning + body + "\n}", "C3138", library=stdlib)
    for body in (
        "list.append(move(owner)); other.append(list.removeAt(index));",
        "list.append(move(owner)); if (flag) other.append(list.removeAt(0));",
        "list.append(move(owner)); opaque(list); other.append(list.removeAt(0));",
        "for (def held <- list) { def removed := list.removeAt(0); other.append(move(removed)); }",
    ):
        compare(owning + body + "\n}", library=stdlib)
    # The conditional needs an explicit common type before the lifetime
    # pass can merge the two different, definitely owned handles.
    choice = owning + "list.append(move(owner)); def alias := list; other.append(move(list)); "
    use = " a = if (flag) item else alias; other.append(a); }"
    compare(choice + "def" + use, "C3016", library=stdlib)
    compare(choice + "Object" + use, "C3138", library=stdlib)
    overloads = Path(__file__).resolve().parents[2] / "Semantic/Inputs/collection/standard"
    compare("using std::collections; typedef<class> C(pub int n); "
            "fn<int> f(std::OwningList<C> list) { list.append(C::new(42)); def item := list.get(0); "
            "list.append(0 -> usize); list.clear(); return item.n; }", library=overloads)
    compare("typedef<class> OwningList { pub mt append(Object item) {} } "
            "fn f(OwningList list, Object item) { list.append(item); list.append(item); }")
    compare("fn mutate() { int[]? items = [1]; int arg = { items = null; return 1; }; "
            "if (items != null) items.append(arg); }", "C3062")

    # Match the use site and the operations on all paths reaching it.
    memory = "using std::memory; using namespace std; "
    for text in (
        "fn f() { int x = 42; free(x); }",
        "fn f() { int x = new(1); }",
        "fn f(int n) { std::free(n); }",
        "fn f() { new(42); }",
        "fn<int> f() = new(42); fn g() { def cb = f; }",
    ):
        compare(memory + text, "C2014", library=stdlib)
    for text in (
        "fn f() { int x = 42; move(x); }",
        "fn f() { int[] x = [42]; move(x); move(x); }",
        "fn f(bool flag) { int[] x = [42]; if (flag) move(x); else { def y = move(x); } x = [1]; }",
        "fn f(bool again) { int[] x = [1]; while (again) { def y = move(x); } }",
        "fn<int> f() { int[] x = [1]; int n = { move(x); return 1; }; return n + n; }",
    ):
        compare(memory + text, "C3161", library=stdlib)
    compare(memory + "fn f() { int x |1..=42| = 43; }", "C3144", library=stdlib)
    compare(memory + "fn f() { int x |1..=42| = 7; x = 43; }", "C3144", library=stdlib)
    compare(memory + "fn f() { int? x = 1; int?& r = x; "
            "if (r != null) { x = null; int n = r + 1; } }", "C3062", library=stdlib)

    # Only a present payload can be cast to a non-nullable type. Discard
    # accepts any result count, but a single-result return requires a value.
    compare("fn<char> read(final char? value) = value -> char;", "C3062")
    compare("fn<int> read(final float? value) = value -> int;", "C3062")
    compare("fn<int> read() = null -> int;", "C3062")
    compare("fn<int> read(final float? n) = if (n != null) n -> int else 0;")
    compare("fn f(int? n) = n -> void;")
    compare("fn<int> f() = touch(); fn<void> touch() {}", "C3032")
    compare("fn<int, int> f() = touch(); fn<void> touch() {}", "C3054")

    # A write uses the original destination even if its RHS redirects p.
    cells = "int? a = null; int? other = null; def p = &a; "
    store = "*p = if (b) { p = &other; 42; } else 0; "
    compare("fn<int> f(bool b) { " + cells + store + "return a; }")
    compare("fn<int> f(bool b) { " + cells + store + "return *p; }", "C3032")
    clear = "fn clear(int?* const* slot) { **slot = null; } "
    present = "int? a = 42; int? other = null; def p = &a; def q = &other; "
    compare(clear + "fn<int> f() { " + present + "clear(&q); return *p; }")
    compare(clear + "fn<int> f() { " + present + "clear(&p); return a; }", "C3032")
    compare("fn reset(int?& x, int n) { x = null; } fn<int> f() { " + present +
            "reset(*p, if (true) { p = q; 1; } else 0); return a; }", "C3032")
    compare("fn<int> f(bool b) { " + present +
            "if (b) p = q; if (*p == null) return 0; *q = null; return *p; }", "C3032")
    compare("fn<int> f(bool b) { " + present +
            "if (b) p = q; int?& alias = *p; alias = null; return a; }", "C3032")
    for mutation in ("*p = null;", "int?& r = a; r = null;", "def r = &a; *r = null;", "clear(&p);"):
        compare(clear + "fn f(bool b) { " + present + "while (b) { int value = *p; " + mutation + " } }", "C3003")

    bounded = "fn f(bool b) { int n |0..=42| = 40; def p := &n; "
    for update in ("n += 3;", "n = n + 3;", "n += 2; n++;", "if (b) n = 42; else n = 42; n++;"):
        compare(bounded + update + " }", "C3144", library=stdlib)
    compare(bounded + "if (b) n = 42; n++; }", library=stdlib)
    compare(bounded + "int? other = 1; other++; int copy = other; }", library=stdlib)
    compare("fn f() { float v |0.0..=42.0| = 40.0; v += 3.0; }", "C3144", library=stdlib)

    # Number keeps the declared type for metadata. A successful test
    # gives a class or interface view only on paths that prove it.
    amount = "typedef<class> Amount(pub int n) : Number { pub Amount(int v, int tag) : (v) {} } "
    compare(amount + """
        fn<int> read(Number? x) {
            if (!(x is Amount) || x.n == 0) return 0;
            return x.n;
        }
    """, library=stdlib)
    for code, text in (
        ("C3071", amount + "fn<int> read(Number x) { if (!(x is Amount)) return 0; x = 1; return x.n; }"),
        ("C3071", amount + "fn<int> read(Number x, bool b) { if (b) { if (!(x is Amount)) return 0; } return x.n; }"),
        ("C3062", amount + "fn<int> read(Number? x) { if (x is Amount?) return x.n; return 0; }"),
        ("C3032", "fn<int> read(Number x) { if (x is int) return x; return 0; }"),
        ("C3062", "fn<bool> check(Number? v) = v is Constrained;"),
        ("C3062", "fn<bool> check(Number? v) = v::accepts(1);"),
        ("C3062", "fn<bool> check(bool flag) { Number? v = if (flag) 1 else 2; return v::accepts(1); }"),
        ("C3128", "fn change(int n) { n -> Constrained(0..8); }"),
        ("C3128", "fn change(Number n) { n <- Constrained; }"),
        ("C3130", "fn<bool> check(int n) = n::accepts(2);"),
        ("C3130", "fn<bool> check(int n) = n::Constrained::accepts(2);"),
        ("C3130", "fn<bool> check() { int n |0..4| = 1; return (n + 0)::accepts(2); }"),
        ("C3143", "fn check() { float<16> v |(0.0 / 0.0)..=0.0| = 0; }"),
        # The candidate label belongs to the declaration in std/numeric.co.
        ("C3024", "fn<bool> check() { int<8> n |0..4| := 1; return n::accepts(128); }"),
        ("C3024", "fn<bool> check() { float<16> n |0.0..4.0| := 1.0; return n::accepts(1); }"),
        ("C3065", "fn<bool> check() { int n |0..4| := 1; return n::accepts(bad = 2); }"),
    ):
        compare(text, code, library=stdlib)

    # A concrete Number implementation need not be a numeric scalar.
    # Check both application spans and the first error in a specialized body.
    credit = "typedef<class> Credit : Number {} "
    absent = credit + "fn<Range<T>?> absent<T: Number>(T n) = null; "
    for call in ("absent(n)", "absent<Credit>(n)"):
        compare(absent + "fn f(Credit n) { " + call + "; }", "C3139", library=stdlib)
    compare(absent + "fn f() { absent(1); }", library=stdlib)
    compare("using std::range; " + credit + "fn f(Credit n) { std::range(n, n); }", "C3139", library=stdlib)
    compare(credit + "typedef<struct> Wrap<T: Number> { pub Range<T>? bounds; } fn f(Wrap<Credit> w) {}",
            "C3139", library=stdlib)
    compare("fn f(Range<string>?[] bounds) {}", "C3139", library=stdlib)
    compare("fn f() { Range<bool>? bounds = null; }", "C3139", library=stdlib)
    compare("fn f(range<int> bounds) {}", "C3012", library=stdlib)
    compare("fn<Range<float>> bad() = 1.0 .. (1.0 / 0.0);", "C3139", library=stdlib)
    compare("fn<Range<float>> bad() = {0.0 / 0.0, 1.0, false};", "C3139", library=stdlib)
    compare("fn<Range<float<16>>> bad() = {0.0, 256.0 * 256.0, true};", "C3139", library=stdlib)
    for membership in ("n is (0.0 .. (1.0 / 0.0))", "n == (0.0 .. (1.0 / 0.0))", "(0.0 .. (1.0 / 0.0)) != n"):
        compare(f"fn<bool> bad(float n) = {membership};", "C3070", library=stdlib)

    # Neither spelling nor field order alone identifies the standard type.
    shadow = "typedef<struct> Range<T> { pub T start, pub T end, pub bool inclusive; }"
    compare(shadow + " fn f(Range<int> r) { for (def n <- r; n++) {} }", "C3068", library=stdlib)
    ranges = root / "ranges"
    (ranges / "std").mkdir(parents=True)
    compare("namespace std { pub " + shadow + " } fn f() { def r = 1..2; }", "C3012", library=ranges)
    library_type = ranges / "std/range.co"
    library_type.write_text("namespace std { pub " + shadow + " }", encoding="utf-8")
    compare("fn f() {}", "C3139", library=ranges)
    library_type.write_text(
        "namespace std { pub typedef<struct> Range<T> { pub T end, pub T start, pub bool inclusive; } }",
        encoding="utf-8")
    compare("fn f() {}", "C3139", library=ranges)

    # A known test can remove a fallthrough path. Both arms still type-check.
    for text in (
        "fn<int> f(int<12>[3] a) { if (a::size == 3) return 1; }",
        "fn<int> f(int<12> x) { if (x::size == 2) return 1; }",
        "fn<int> f() { bool ok := 2 + 2 == 4; if (!(!ok)) return 1; }",
        "fn<int> f(bool b) { if (b || true) return 1; }",
        "fn<int> f(bool b) { if (b) return 0; else if (1 < 2) return 1; }",
        "fn<int> f(int? x) { if (x != null || false) return x; return 0; }",
        "fn<int> f(int? x) { if (true && x == null) return 0; return x; }",
        "fn<int> f() { while (1 == 1) { if (1 == 2) break; } }",
        "fn<int> f(int? x) { if (x == null) return 0; do { int y = x; x = null; } while (1 == 2); return 0; }",
        "using std::system; fn<int> f(bool b) { if (b || std::exit(1)) return 1; }",
    ):
        compare(text, library=stdlib)
    for text in (
        "fn<int> f() { if ((int<12>::size - 1) == false) return 1; }",
        "fn<int> f(bool b) { if (b && true) return 1; }",
        "fn<int> f() { bool ok = true; if (ok) return 1; }",
        "fn<int> f() { bool ok := true && true; if (ok) return 1; }",
        "fn<int> f() { if (2 is 1..3) return 1; }",
        "fn<int> f() { if (if (true) true else false) return 1; }",
    ):
        compare(text, "C3033", library=stdlib)
    compare("fn<int> f() { if (1 == 1) return 1; else { int bad = true; } }", "C3003", library=stdlib)
    compare("fn<int> f(int? x) { if (x != null || true) return x; return 0; }", "C3032", library=stdlib)
    compare("fn f() { int<12>::alignment; }", "C3043", library=stdlib)

    # Check both the step result and the operator's own diagnostic span.
    for code, text in (
        ("C3003", "typedef<struct> Step { pub operator +(int n, self) -> int<8> = 1; } "
                  "fn f(Step s) { for (int n <- 0..3; n += s) {} }"),
        ("C3003", "fn f() { for (float<16> n <- 0.0..4.0; n += 1) {} }"),
        ("C3007", "fn f() { for (int n <- 0..3; n += true) {} }"),
        ("C3062", "fn f(Range<int>? r) { for (int n <- r; n++) {} }"),
        ("C3068", "fn f(Range<int> r) { for (float n <- r; n++) {} }"),
        ("C3068", "fn f(int end) { for (int<8> n <- (0..end)) {} }"),
        ("C3068", "fn f() { for (float n <- 0.0..(1.0 / 0.0)) {} }"),
        ("C3068", "fn f(int[] xs) { for (int n <- xs; n += 1) {} }"),
        ("C3068", "fn f() { for (float n <- 0.0..=1.0; n += 1.0 / 0.0) {} }"),
    ):
        compare(text, code, library=stdlib)

    # Both sides are type checked, but only the selected path must be
    # evaluable. Compare source labels as well as diagnostic identifiers.
    compare("""
        fn<int> read() = 7;
        const bool ON = true || 1 % 0 == 0;
        const bool OFF = false && 1 / (2 - 2) == 0;
        const int VALUE = if (OFF) read() else if (ON) 42 else 2 ** -1;
        const usize WIDTH = (if (ON) "é\\0" else "oops")::size;
        fn<int> use(int[WIDTH] row) = row[1];
    """)
    compare("""
        fn<int> read(int?[] row) {
            string text := "é" + "b";
            if (row[text::size] == null) return 0;
            return row["ab"::size];
        }
    """)
    for code, text in (
        ("C3002", "const Range<int> R = 1..=3; fn f() { R.end++; }"),
        ("C3005", "const int N = (1.0 / 0.0) -> int;"),
        ("C3018", "const int N = if (false) 1 else 2 ** -1;"),
        ("C3020", "const int N = if (true) 42 else missing();"),
        ("C3028", "const Range<float<16>> R = {0.0, 7e4, true};"),
        ("C3038", "const int N = -1; fn f(int[N] a) {}"),
        ("C3038", 'const string N = "2"; fn f(int[N] a) {}'),
        ("C3038", "const int N = 2; fn f(int N, int[N] a) {}"),
        ("C3038", "const int N = 3; fn f(int N) { int[N] a = [1, 2, 3]; }"),
        ("C3039", "typedef<enum> Color { pub Red; } const Color BAD = Color::values[1];"),
        ("C3048", "const usize WIDTH = bool::type::width;"),
        ("C3050", "const int ZERO = 2 - 2; const int N = if (false) 0 else 1 / ZERO;"),
        ("C3050", "const bool FAIL = true && 1 / (3 - 3) == 0;"),
        ("C3051", "const bool FAIL = false || int::min % -1 == 0;"),
        ("C3051", "fn<int<8>> value() = int<8>::min % -1;"),
        ("C3070", "const bool BAD = 1.0 is (0.0 / 0.0)..1.0;"),
        ("C3082", "typedef<enum> E(pub { int[2] row = [1, 2] }) { pub A; mt change() { row[0]++; } }"),
        ("C3089", "typedef<struct> Box { const int N = 2; } fn f(int[Box.N] a) {}"),
        ("C3095", "const int N = E.A.code; typedef<enum> E(pub int code) { pub A; }"),
        ("C3139", "const Range<float> BAD = 1.0..(1.0 / 0.0);"),
        ("C3143", 'fn f() { string s = "ab"; usize n |0..=s::size| = 1; }'),
        ("C3144", "const Range<int> R = 1..3; fn f() { int n |R| = 3; }"),
        ("C3149", "const Range<int> R = 1..=3; fn<int<3>> f(int<3> x) = x << R.end;"),
        ("C3150", "const Range<int>? R = 1..3;"),
        ("C3150", 'fn<bool> pick() = true; const usize N = (if (pick()) "ok" else "ok")::size;'),
        ("C3150", "typedef<enum> E { pub A; pub operator<int> ->() = 42; } const int N = E.A -> int;"),
        ("C3150", 'typedef<enum> E { pub A; pub operator ::name() -> string = "abc"; } const usize N = E.A::name::size;'),
        ("C3150", "typedef<enum> E { pub A; pub operator ==(E x) = false; } const bool B = E.A == E.A;"),
        ("C3151", "const int N = E.A.code; typedef<enum> E(pub int code) { pub A(N); }"),
        ("C3151", "typedef<enum> E(pub int code = N) { pub A; } const int N = E.A.code;"),
        ("C3151", "fn f(int[N] a) {} const usize N = int[M]::size; const usize M = N;"),
        ("C3151", "fn<int> z(int[N] xs) = xs[0]; const int N = z([2]);"),
    ):
        compare(text, code, library=stdlib)
    # A supplied payload points back to its case. A header default has
    # no case label, even when a constant first reads it through a case.
    for text in (
        "typedef<enum> E(int n) { A(1 + 2); }",
        "typedef<enum> E(int n) { A(-(1 + 2)); }",
        "typedef<enum> E(int n) { A(-(1 -> int)); }",
        "typedef<enum> E(int n) { A(true, 2); }",
        "typedef<enum> E(pub int n = 1) { pub { A, B(((false))); } }",
        "typedef<enum> Café (\r\n    pub int clé\r\n) { pub Été(3), 測試(false); }",
        "typedef<struct> Pair<T,U> { pub T a; pub U b; } typedef<enum> E(Pair<int,bool> n) { A(1); }",
        "const int N = E.A.code; typedef<enum> E(pub int code) { pub A(false); }",
        "const int N = E.A.code; typedef<enum> E(pub int code = false) { pub A; }",
    ):
        compare(text, "C3095")
    compare("const int N = 5; typedef<enum> E(int n = N) { A(-N), B; }")
    compare("typedef<enum> E(int<8> n) { A(127.99 -> float<16> -> int<8>); }", "C3005")
    compare("typedef<enum> E(int<8> n = 127.99 -> float<16> -> int<8>) { A; }", "C3005")

    for code, text in (
        ("C3001", "fn f(){def x = 3; def x = 4;}"),
        ("C3002", "fn f(){def x := 3; x = 4;}"),
        ("C3002", "typedef<class> C(pub int x); fn f(C c){ c.x = 2; }"),
        ("C3002", "const int A = 3; fn f(){ A = 1; }"),
        ("C3003", "fn f(){int n = true;}"),
        ("C3004", "fn f(){int<8> n = 128;}"),
        ("C3005", "fn f(){int n = true -> int;}"),
        ("C3006", "fn f(){def x = !1;}"),
        ("C3007", "fn f(){def x = true + 2;}"),
        ("C3008", "fn f(int a, int<12> b){def x = a+b;}"),
        ("C3012", "fn<Missing> f() = 2;"),
        ("C3014", "fn f(){if (1) {}}"),
        ("C3016", "fn f(){def x = if(true) 1 else false;}"),
        ("C3020", "fn f(){def x = z; int z = 2;}"),
        ("C3023", "fn g(int x) {} fn f(){g();}"),
        ("C3024", "fn g(int x) {} fn f(){g(true);}"),
        ("C3030", "fn<int> f(){return;}"),
        ("C3032", 'fn<int> f(){return "hello";}'),
        ("C3033", "fn<int> f(bool b){if (b) return 2;}"),
        ("C3032", "fn<int> f(int? n){if(n == null) return 0; n = null; return n;}"),
        ("C3038", "fn f(){int[2][1] a = [[1],[2,3]];}"),
        ("C3038", "fn f(){int[] a = [1,true];}"),
        ("C3032", "fn f(){int a, bool b = {return true, 1;};}"),
        ("C3033", "fn f(){int a, int b = {};}"),
        ("C3041", "fn f(){def a, b = {return 1, 2;};}"),
        ("C3042", "fn f(){int a, int b = {return 1, 2;}; a = 1;}"),
        ("C3045", "fn f(){int n = 3; n::size = 4;}"),
        ("C3050", "fn f(){def x = 4 / 0;}"),
        ("C3054", "fn<int,bool> f() = 1;"),
        ("C3054", "fn f(){int a, int b = {return 1;};}"),
        ("C3055", "fn<int,int> pair() = 1, 2; fn f(){int x = pair();}"),
        ("C3055", "typedef<struct> S {pub int n; pub mt<int,int> pair() = n, n;} fn f(S? s){s?.pair();}"),
        ("C3056", "fn f(bool b){def x, y = if (b) {1, 2;} else {1;};}"),
        ("C3057", "fn f(){int a, b = 0; a, b = 1, 2, 3;}"),
        ("C3058", "fn<int,int> pair() = 1, 2; fn f(){int a, b = pair();}"),
        ("C3061", "fn f(){def x, y = 42, null;}"),
        ("C3061", "fn f(int? n){def x = n;}"),
        ("C3062", "typedef<struct> S {pub int x;} fn<int> f(S? x) = x.x;"),
        ("C3062", 'fn f(){string? s = "x"; int a, bool b = {s = null; return 1, true;}; '
                  'a; s = "restored"; b; s::size;}'),
        ("C3062", 'fn f(){string? s = "x"; int a, bool b = {s = null; return 1, true;}; '
                  'void nested = {b;}; nested; s::size;}'),
        ("C3065", "fn g(int x) {} fn f(){g(y=42);}"),
        ("C3069", "fn f(){break;}"),
        ("C3080", "typedef<struct> S {S x;}"),
        ("C3089", "typedef<struct> S {int n;} fn f(){S s = {1};}"),
        ("C3089", "typedef<class> C {def<int> hidden=1; default state Ready;} "
                  "typedef<state<void>> Ready for C {pub mt<int> read()=self.hidden;}"),
        ("C3091", "typedef<class> C {def<int> x = read(self);} fn<int> read(C instance) = 1;"),
        ("C3093", "typedef<class> C { operator *(int a, int b) = a; }"),
        ("C3093", "typedef<class> C { operator +(int x ?: 1) = x; }"),
        ("C3093", "typedef<class> C { operator<int> +(int x) = x; }"),
        ("C3093", "typedef<class> C { operator +=(int x, self) {} }"),
        ("C3093", "typedef<class> C { operator ==(int x) -> int = x; }"),
        ("C3093", "typedef<class> C { operator +(int x) = null; }"),
        ("C3093", "typedef<class> C { operator []=(int i, int value) {} }"),
        ("C3093", "typedef<struct> S {int n; operator []?(int i){n++; return true;}}"),
        ("C3093", "typedef<struct> S {mt<bool> ok() = true; operator []?(int i) = ok();}"),
        ("C3094", "typedef<struct> A {pub operator +(B x) = 1;} "
                  "typedef<struct> B {pub operator +(A x, self) = 2;} fn<int> f(A a, B b) = a + b;"),
        ("C3094", "typedef<struct> S {pub operator +(string s) = 1;} fn<int> f(S s) = s + 1;"),
        ("C3094", "typedef<struct> S {operator []?(int i) = true; pub operator []=(int i, int v) {}} "
                  'fn f(S s){s[0] = "bad";}'),
        ("C3089", "typedef<struct> S {operator +(int n) = n;} fn<int> f(S s) = s + 1;"),
        ("C3039", "typedef<struct> S {pub operator [](int i) = i;} fn f(S s){s[0] = 42;}"),
        ("C3024", 'typedef<struct> S {pub operator [](int i) = i;} fn<int> f(S s) = s["bad"];'),
        ("C3023", "fn<T> build<T: new(int a, int b)>() = T::new();"),
        ("C3135", "typedef<class> C {pub C(int n) : () {}} "
                  'fn<T> make<T: new(string s)>() = T::new("x"); fn f(){make<C>();}'),
        ("C3095", "typedef<enum> E(int n) {A;}"),
        ("C3109", "fn<T> id<T>(T n) = n; fn g(){id<int,bool>(1);}"),
        ("C3119", "typedef<interface> I : I {}"),
        ("C3121", "typedef<interface> I {pub mt<int> f();} typedef<class> C : I {pub mt<bool> f()=true;}"),
        ("C3122", "typedef<interface> I {pub mt<int> f();} typedef<class> C : I {}"),
        ("C3126", "typedef<class> C {default state<void> A; default state<void> B;}"),
        ("C3127", "typedef<class> C {pub state<int> ::read(); state<void> A {mt<bool> read()=true;}}"),
        ("C3128", "typedef<class> C {} fn f(C c){c -> Missing(0);}"),
        ("C3128", "typedef<class> C {pub state<void> Ready;} typedef<class> D {} fn f(D d){d is Ready;}"),
        ("C3129", "typedef<class> C {default state<int> A;}"),
        ("C3129", "typedef<class> C {pub state<int> A;} fn f(C c){c -> A(false);}"),
        ("C3130", "typedef<class> C {pub default state<void> A; pub state<void> B {pub mt<int> read()=1;}} "
                  "fn f(){def c=C::new(); c::B::read();}"),
        ("C3130", "typedef<class> C {pub state<void> A {pub mt<int> read()=1;} "
                  "pub state<void> B {pub mt<int> read()=2;}} fn f(){def c=C::new(); c -> A; c -> B; c::read();}"),
        ("C3130", "typedef<class> C {pub state<void> A {pub mt<int> read()=1;}} "
                  "fn f(C c){c <- A; c::A::read();}"),
        ("C3130", "typedef<interface> Host {} typedef<class> C : Host {pub state Shared; "
                  "pub state<void> A {pub mt<int> read()=1;} pub state<int> B {pub mt<int> read()=state;}} "
                  "typedef<state<void>> Shared for Host {pub mt<int> test(){self -> A; self -> B(2); return self::read();}}"),
        ("C3131", "typedef<state<void>> Bad for int {}"),
        ("C3131", "typedef<class> A {} typedef<state<void>> Ready for A; typedef<class> B {pub state Ready;}"),
        ("C3135", "fn f<T: int<_>>(T value){} fn g(){f(true);}"),
        ("C3137", "fn f<T>(){} fn g(){f();}"),
        ("C3150", "const int A = f(); fn<int> f() = 2;"),
        ("C3151", "const int A = B; const int B = A;"),
    ):
        compare(text, code)

    # Reusing a template is legal until the same specialization occurs
    # twice on one field path. Class handles terminate the path.
    cell = "typedef<struct> Cell<T> { T value; }\n"
    wrap = "typedef<struct> Wrap<T> { T data; }\n"
    compare(cell + "typedef<struct> Pair { Cell<Cell<int>> left, Cell<Cell<int>> right; }")
    compare(cell + "typedef<class> Node { def<Cell<Node>?> next = null; }\n"
            "typedef<struct> Root { Cell<Node> head; }")
    compare(cell + "typedef<struct> Loop { Cell<Loop?[]> link; }", "C3080")
    compare("typedef<struct> Loop { Loop[] next; }", "C3080")
    compare(wrap + "typedef<struct> Cell<T, U = Wrap<T>> { U value; }\n"
            "typedef<struct> Item { Cell<Item> link; }", "C3080")
    compare("typedef<struct> Expands<T> { Expands<T[]> next; }", "C3115")
    compare(cell + "typedef<struct> Expands<T> { Expands<Cell<T>> next; }", "C3115")
    compare("typedef<struct> Loop { Loop next; }\nfn bad() { missing(); }", "C3020")

    # Each module supplies its own private Item. Compare the entire
    # diagnostic so the closing field and the template label must agree.
    (root / "layouts.co").write_text("pub " + cell + "pub " + wrap)
    header = "using layouts: Cell, Wrap;\ntypedef<struct> Item { "
    first = root / "first.co"
    first.write_text(header + "Cell<Wrap<Item>> firstBack; }")
    (root / "second.co").write_text(header + "Cell<Wrap<Item>> secondBack; }")
    entry = "using layouts: *;\nusing first: *;\nusing second: *;"
    compare(entry, "C3080")
    compare("using layouts: *;\nusing second: *;\nusing first: *;", "C3080")
    first.write_text(header + "Cell<Wrap<Item>?> firstBack; }")
    compare(entry, "C3080")
    first.write_text(header + "int value; }\ntypedef<struct> Host { Cell<Wrap<Item>> item; }")
    compare(entry, "C3080")

    # Public signatures expose their type arguments and enclosing types.
    # Compare every label, including the pub keyword that exported a block.
    hidden = "typedef<class> Hidden {}\npub typedef<class> Box<T> {}\n"
    for declaration in (
        "pub { fn ok() {} fn<Hidden> leak() = Hidden::new; }",
        "pub { typedef<class> Api(Hidden value); }",
        "pub typedef<class> Api { pub { mt<Hidden> read() = Hidden::new; } }",
        "typedef<class> Other {} pub fn<Hidden> leak(Other value) = Hidden::new;",
        "pub fn use(Box<Box<Hidden>>[] values) {}",
        "pub fn f<T: Hidden>(T x) {}",
        "pub fn f<T: new(Box<Hidden> value)>(T x) {}",
        "pub typedef<class> Api<T = Hidden> {}",
        "pub typedef<class> Child : Hidden {}",
        "pub typedef<class> Api { pub def<Hidden?> field = null; }",
        "pub typedef<class> Api { pub state<Hidden> ::read(); }",
        "pub typedef<class> Api { default state<void> Idle { pub mt<Hidden> leak(Hidden item) = item; } }",
        "pub typedef<class> Api { pub state Open; } typedef<state<Hidden>> Open for Api;",
        "pub typedef<struct> Value { pub operator +(int n) = Hidden::new; }",
    ):
        compare(hidden + declaration, "C3117")
    compare(hidden + "pub typedef<class> Api { mt<Hidden> keep(Hidden x) = x; }")
    compare(hidden + "typedef<class> Api { pub mt<Hidden> keep(Hidden x) = x; }")
    compare(hidden + "pub fn<Hidden> id<Hidden>(Hidden value) = value;")
    compare(hidden + "pub fn f(Hidden x) {} pub fn f(Hidden y) {}", "C3019")
    catalog = ("pub typedef<class> Catalog { typedef<class> Secret { pub typedef<class> Leaf {} } "
               "mt<Secret> keep(Secret item) = item; }\n")
    compare(catalog)
    compare(catalog + "fn use(Catalog.Secret item) {}", "C3132")
    compare(catalog + "fn use() { Catalog.Secret::new; }", "C3132")
    compare(catalog + "fn<typeinfo> read() = Catalog.Secret.Leaf::type;", "C3132")
    compare(catalog + "fn use(Catalog.Missing item) {}", "C3012")

    # A virtual method keeps its original contract through intermediate overrides.
    virtual = "typedef<class> Base { pub virtual mt<int, bool> go(int n) = n, true; }\n"
    for method in ("pub mt<int, bool> go(int n) = n, true", "override mt<int, bool> go(int n) = n, true",
                   "pub override mt<int, bool> go(int n ?: 7) = n, true"):
        compare(virtual + "typedef<class> Child : Base { " + method + "; }", "C3133")
    compare(virtual + "typedef<class> Mid : Base { pub override mt<int, bool> go(int m) = m, true; }\n"
            "typedef<class> Child : Mid { pub override mt<int> go(int n) = n; }", "C3133")
    compare(virtual + "typedef<class> Child : Base { pub override mt<int, bool> go(bool b) = 1, b; }", "C3123")
    compare("typedef<class> Base { virtual mt go() {} }", "C3133")
    compare("typedef<class> Base<T> { pub virtual mt<T> get(T x) = x; } "
            "typedef<class> Child : Base<int> { pub override mt<int> get(int value) = value; }")

    # A conflict names the first two surviving bodies in parent order.
    left = "typedef<interface> Left { pub mt<int> pick() = default (1); }\n"
    right = "typedef<interface> Right { pub mt<int> pick() = default { return 2; } }\n"
    both = "typedef<class> Both : Left, Right {}\n"
    compare(left + right + "typedef<class> Both : Right, Left {}", "C3124")
    compare(left + right + "typedef<interface> Child : Left { pub mt<int> pick() = default (3); }\n"
            "typedef<class> Both : Left, Right, Child {}", "C3124")
    compare(left + right + "typedef<interface> Child : Left, Right { pub mt<int> pick() = default (3); }\n"
            "typedef<class> Both : Left, Right, Child {}")
    compare(left + right + "typedef<class> Both : Left, Right { pub mt<int> pick() = 3; }", "C3123")
    compare(left + right + "typedef<class> Both : Left, Right { pub override mt<int> pick() = 3; }")
    compare(left + "typedef<interface> Child : Left { pub mt<int> pick(); }", "C3121")
    compare(left + "typedef<interface> Right { pub mt<bool> pick(); }\n" + both, "C3121")
    compare(left + "typedef<interface> Right { mt<int> pick() = default (2); }\n" + both)
    compare(left + "typedef<interface> Right { pub mt<int> pick(int n) = default (n); }\n" + both)
    compare("typedef<interface> A { pub mt<int> z(); pub mt<int> a(); } typedef<class> C : A {}", "C3122")
    compare("typedef<interface> A { pub mt<int> f(int a); } typedef<interface> B { pub mt<int> f(int b); } "
            "typedef<interface> C : A, B {}", "C3121")
    compare("typedef<interface> A<T> {} typedef<interface> B : A<int> {} typedef<class> C : B, A<bool> {}", "C3120")
    generic = ("typedef<interface> A<T> { pub mt<int> pick(T x) = default (1); }\n"
               "typedef<interface> B { pub mt<int> pick(int x) = default (2); }\n")
    compare(generic + "typedef<class> C : A<int>, B {}", "C3124")
    compare(generic + "typedef<class> C : A<bool>, B {}")

    # Each imported declaration needs its own CRLF offset adjustment.
    first = ("// café\r\n\r\npub " + left).encode()
    second = ("// Right\r\n\r\n\r\npub " + right).encode()
    (root / "left.co").write_bytes(first)
    (root / "right.co").write_bytes(second)
    (root / "pair.co").write_bytes(first + second)
    compare("using left: Left; using right: Right;\n" + both, "C3124")
    compare("using pair: Left, Right;\n" + both, "C3124")
    compare("using left: Left;\n" + right + both, "C3124")
    compare("using right: Right;\n" + left + both, "C3124")

    (root / "helper.co").write_text("pub fn<int> twice(int n) = 2 * n; fn<int> hidden() = 1;")
    (root / "api.clib").write_text("pub using helper: twice;")
    (root / "front.co").write_text("using back: second; pub fn<int> first() = second();")
    (root / "back.co").write_text("using front: first; pub fn<int> second() = 42;")
    compare("using front: first; fn<int> f() = first();")
    compare("using api: *; fn<int> f() = twice(21);")
    compare("using helper; fn<int> f() = helper::twice(21);")
    compare("using helper: hidden;", "C3103", exact=False)
    compare("using helper: missing;", "C3102", exact=False)
    compare("using missing: twice;", "C3098")
    (root / "back.co").write_text("pub fn<int> second() = unknown();")
    compare("using front: first; fn<int> f() = first();", "C3020")
    (root / "helper.clib").write_text("")
    compare("using helper: twice;", "C3099", exact=False)
    compare('using std::console; fn f(){std::println("hi");}', library=stdlib)
    compare('using std::console; fn f(){std::println(value=42);}', "C3065", library=stdlib)
    for code, text in (
        ("C3072", "fn f() { int<128>::min.abs(); }"),
        ("C3073", "fn f(int<12> n) { n.clamp(3, 1 + 1); }"),
        ("C3074", "fn f(int n) { n.toStringRadix(36 + 1); }"),
        ("C3075", "fn f() { (0.0 / 0.0).signum(); }"),
        ("C3076", "fn f(float n) { n.clamp(n, 0.0 / 0.0); }"),
        ("C3076", "fn f(float n) { n.clamp(2.0, 1.0); }"),
        ("C3049", 'fn f(int n) { n.toStringRadix("x"); }'),
        ("C3065", "fn f(int n) { n.clamp(low = 1, high = 2); }"),
        ("C3044", "fn<string> f() = int::str;"),
        ("C3062", "fn<string> f(int? n) = n::str;"),
        ("C3062", "fn f(int? n) { n.abs(); }"),
        ("C3020", "using std::system; fn f() { std::exit(0).abs(missing); }"),
        ("C3071", "using std::system; fn f() { std::exit(0).unknown(); }"),
        ("C3024", "using std::system; fn f() { std::exit(std::exit(0), true); }"),
    ):
        compare(text, code, library=stdlib)
    compare("fn f(int n) { n.toStringRadix(2); n.toStringRadix(36); n.toStringRadix(n); }", library=stdlib)
    compare("using std::system; fn<int> f(int<129> upper) { std::exit(0).clamp(0, upper); }", library=stdlib)

    # A replacement library can add ordinary labelled overloads and omit
    # the primitive formatter, including for nullable array elements.
    partial = root / "partial"
    (partial / "std").mkdir(parents=True)
    (partial / "std/console.co").write_bytes((Path(stdlib) / "std/console.co").read_bytes())
    (partial / "std/primitive.co").write_text("""
        namespace std { pub typedef<intrinsic "primitive.string"> String {
            pub mt<bool> contains(self other) = false;
            pub mt<bool> contains(int i) = true;
        } }
    """)
    compare('fn<bool> f(string s) = s.contains(i = 1);', library=partial)
    compare('fn<bool> f(string s) = s.contains(other = "x");', "C3065", library=partial)
    compare('fn<string> f(int n) = n::str;', "C3043", library=partial)
    compare('fn<string> f(char?[] a) = #"{a}";', "C3040", library=partial)
    compare('using std::console; fn f(bool b) { std::print(b); }', "C3049", library=partial)

    compare("fn take(int[] xs) {} fn take(int... xs) {}", "C3019")
    compare("fn count<T>(T... values) {} fn f() = count();", "C3137")
    (root / "Packs.co").write_text("""
        pub fn add(int... numbers, int expected) {}
        pub fn sum(int... numbers) {}
    """)
    compare("using Packs: add; fn f() = add(1, 2, expected = 3);", "C3065")
    compare("using Packs: sum; fn f() { int[] xs = [1]; sum(xs, 4); }", "C3038")
    compare("using Packs: sum; fn f() = sum(numbers = 7);", "C3003")
    compare("using Packs: sum; fn f() { def callback := sum; callback(1, 2); }", "C3023")
    for args in ('"λ😀%q", 42', '"%s %.2f", ["ok", 42]', '"%% %i", [1, 2]'):
        compare(f"using std::format; fn<string> bad() = std::format({args});", "C3152", library=stdlib)
    compare("""
        using std::format;
        fn<string> bad() {
            bool text := 1 + 1 < 2;
            return std::format(if (text) "%s" else "%i", "oops");
        }
    """, "C3152", library=stdlib)
    compare("fn grow<T>() = grow<T[]>(); fn f() = grow<int>();", "C3115")
    compare("fn<T> twice<T>(T value) = value + value;", "C3007")
    compare("fn<T> constant<T: Number>() = 42;", "C3032", library=stdlib)
    compare("fn<T> twice<T: Number>(T x) = x + x; fn<int> f() = twice(true);", "C3135", library=stdlib)

    # A width-bound parameter stays present even in a nullable destination.
    # Typed arguments determine the width before literal or result context.
    compare("""
        fn<T> sample<T: unsigned int<_> = unsigned int>(T n ?: 42) = n;
        fn<T> sample<T: unsigned int<_>>(Range<T> bounds) = bounds.end;
        fn<U?> forward<U: operator == & unsigned int<_>>(U n) = sample(n);
        fn<unsigned int<12>?> literal() = sample(42);
        fn<usize?> inferred() = sample();
        fn<bool> truth() = sample(1);
        fn<unsigned int<12>> upper(unsigned int<12> n) = sample(1..n);
        fn<T> shift<T: int<_>, S: unsigned int<_>>(T value, S count) {
            value >>= count;
            return value;
        }
    """, library=stdlib)
    compare("fn f<T: int<_> & new()>() {}", "C3134")
    compare("fn f<T: unsigned int<_> & float<_>>() {}", "C3134")
    compare("fn<T> shift<T: int<_>>(T n, float count) { n >>= count; return n; }", "C3007")
    compare("fn<T> add<T: int<_>, U: int<_>>(T n, U x) = n + x;", "C3007")
    keep = "fn<T> keep<T: unsigned int<_>>(T n) = n; "
    compare(keep + "fn<S> wrong<S: int<_>>(S n) = keep(n);", "C3135")
    compare(keep + "fn f(usize? n) { keep(n); }", "C3135")
    compare(keep + "fn f() { unsigned int<8> n = keep(256); }", "C3024")
    compare("fn<T, T> pair<T: int<_>>() = 1, 2; fn<int<8>?, int<16>> f() = pair();", "C3137")
    compare("fn<T> sum<T: unsigned int<_>>(T n, T m) = n + m; "
            "fn f(usize n, unsigned int<8> m) { sum(n, m); }", "C3137")

    (root / "Names.co").write_text("""
        namespace outer::inner {
            pub typedef<class> Cell(pub int n);
            typedef<struct> Secret {}
            pub fn<int> pick(int x) = x;
            pub fn<int> pick(bool x) = 0;
            pub fn<T> identity<T>(T x) = x;
            pub fn<int> get(int& value) = value;
            pub const int WIDTH = 4;
            fn hidden() {}
        }
    """)
    (root / "Facade.co").write_text("pub using outer::inner::Names: Cell, WIDTH;")
    (root / "Consumer.co").write_text("using outer::inner::Names: pick; pub fn<int> run() = outer::inner::pick(3);")
    (root / "Extra.co").write_text("namespace outer::inner { pub const int OFFSET = 3; }")
    compare("using Names; using Facade; fn<bool> f(Facade::Cell c) = c is Names::outer::inner::Cell;")
    compare("using Names; fn f(int[Names::outer::inner::WIDTH] x) {}")
    compare("using Names; fn f(int[Names::outer::inner::Missing] x) {}", "C3102")
    compare("using Names; fn f(Names::outer::inner::Secret x) {}", "C3103")
    compare("using Names; fn f(Names::bad::Cell x) {}", "C3020")
    compare("using Names; fn f() = Names::outer::inner::hidden();", "C3103")
    compare("using Names; fn f() { def x := Names::outer; }", "C3022")
    compare("using Names; fn f() { def x := Names::outer::inner::pick; }", "C3027")
    compare("using Names; fn f() { def x := Names::outer::inner::identity; }", "C3027")
    compare("using Names; fn f() { def x := Names::outer::inner::get; }", "C3027")
    compare("using Consumer; fn f() = Consumer::outer::inner::pick(3);", "C3102")
    compare("using Consumer: outer;", "C3102")
    compare("pub using outer::inner::Names: WIDTH; fn<int> f() = WIDTH;", "C3020")
    compare("using outer::inner::Names: WIDTH; using namespace outer; fn f() = inner::pick(1);", "C3102")
    compare("using Names: outer; using outer::inner::Extra: OFFSET; using Names; "
            "fn<int> f() = Names::outer::inner::OFFSET;", "C3102")
    compare("using namespace outer::inner; using outer::inner::Extra: OFFSET; using outer::Names; "
            "fn<int> f() = WIDTH + OFFSET;")
    compare("using namespace std;", "C3020")

    # A component may forward declarations even without its own std block.
    library = root / "library"
    (library / "std").mkdir(parents=True)
    (library / "std/core.co").write_text("namespace std { pub fn<int> read() = 42; }")
    (library / "std/forward.co").write_text("pub using std::core: read;")
    (library / "std/prelude.co").write_text("pub fn<int> f(int n) = n; pub fn<int> f(bool b) = 9;")
    compare("using std::forward; fn<int> use() = f(true) + std::read();", library=library)
    compare("using std::forward: read; fn<int> use() = f(std::read());", library=library)

    # Validate the runtime boundary even when the client never calls either function.
    status = 'fn<int> status(string p) = intrinsic "io.path.directory_status";'
    entries = 'fn<string[]?> names(string p) = intrinsic "io.path.read_directory";'
    paths = library / "std/paths.co"
    paths.write_text(f"namespace std {{ {status} {entries} }}")
    compare("using std::paths;", library=library)
    for declaration in (
        status.replace("<int>", "<bool?>"),
        entries.replace("string[]?", "string[]"),
        entries.replace("string p", "int p"),
        entries.replace("string p", "string p, int n ?: 1"),
        status.replace("status(", "status<T>("),
        status.replace("directory_status", "other"),
        status.replace("<int>", "<bool>") + "\n" + status.replace("status(", "again("),
    ):
        paths.write_text(f"namespace std {{ {declaration} }}")
        compare("using std::paths;", "C3136", library=library)
    (library / "std/other.co").write_text(f"namespace std {{ {entries} }}")
    compare("using std::other;", "C3136", library=library)
    compare(f"namespace std {{ {entries} }}", "C3136", library=library)

    # Family identity comes from the binding, even if both the type and
    # method have different names from those in the shipped library.
    numeric = library / "std/numeric.co"
    real = ('pub typedef<intrinsic "primitive.float"> Real : Number { '
            'pub mt<self> magnitude() = intrinsic "float.abs"; }')
    numeric.write_text(f"namespace std {{ pub typedef<interface> Number {{}} {real} }}")
    compare("fn<float<64>> f(float<64> n) = n.magnitude();", library=library)
    compare("using std::numeric; fn f(std::Real? n) {}", "C3012", library=library)
    numeric.write_text(f"namespace std {{ pub typedef<struct> Number {{}} {real} }}")
    compare("fn f() {}", "C3136", library=library)
    numeric.write_text(f"namespace std {{ {real} {real.replace('Real', 'Other')} }}")
    compare("fn f() {}", "C3136", library=library)  # Duplicate family precedes the missing parent.
    numeric.write_text("")
    (library / "std/primitive.co").write_text("""
        namespace std { pub typedef<intrinsic "primitive.char"> Glyph {
            pub mt<self> change(bool upper) = intrinsic "char.map_case";
        } }
    """)
    compare("fn<char> f(char c) = c.change(true);", library=library)

    # Check unused generic bindings, including the exact signature in the diagnostic.
    move = 'pub fn<U> transfer<U>(U value) = intrinsic "memory.move";'
    scalar = 'fn<string> scalar<U>(string spec, usize index, U value) = intrinsic "format.scalar";'
    for module, declaration, code in (
        ("memory", move, None),
        ("memory", move.removeprefix("pub "), "C3136"),
        ("memory", move.replace("transfer<U>", "transfer<U : Object>"), "C3136"),
        ("memory", move.replace("transfer<U>", "transfer<U = int>"), "C3136"),
        ("memory", move.replace("fn<U>", "fn<U?>"), "C3136"),
        ("memory", 'pub fn release<U>(U value) = intrinsic "memory.free";', "C3136"),
        ("format", scalar, None),
        ("format", scalar.replace("U value", "U? value"), "C3136"),
        ("format", scalar.replace("usize index", "int index"), "C3136"),
    ):
        (library / f"std/{module}.co").write_text(f"namespace std {{ {declaration} }}")
        compare(f"using std::{module};", code, library=library)

    # Keep the physical path for opening and the canonical key for lookup.
    (root / "Cafe\u0301").mkdir()
    (root / "Cafe\u0301/Cafe\u0301.co").write_text("pub fn<int> read() = 42;")
    compare("using Café.Café; fn<int> f() = Café::read();")
    if not (root / "Café").exists():
        (root / "Café").mkdir()
        compare("using Café.Café;", "C3099")


def main():
    compiler, bootstrap, directory, root, stdlib = sys.argv[1:]
    with TemporaryDirectory(dir=directory) as scratch:
        check_sources(compiler, bootstrap, Path(scratch), stdlib)

    # Run the same inputs used by the native semantic regression suite.
    fixtures = Path(__file__).resolve().parents[2] / "Semantic"
    for name in (
        "ambiguous-active-states", "argument-binding", "array-shape", "body-overload",
        "constructor-delegation", "invalid-active-state", "invalid-empty-state",
        "deferred-binding", "deleted-alias", "duplicate-member", "enum-payload",
        "field-initialization", "generic-expansion", "generic-number", "index-validator", "integer-storage", "interface-defaults",
        "operator-overrides", "owning-list", "range-endpoint-after-exit", "stdlib-visibility",
        "recursive-storage", "return-position", "typed-locals",
        "Inputs/dispatch/client", "Inputs/dispatch/meter", "Inputs/dispatch/private_nested",
        "Inputs/dispatch/bad_client", "Inputs/dispatch/bounds", "Inputs/dispatch/wrong_override",
    ):
        args = ("--stdlib", stdlib, "--src", fixtures / f"{name}.co")
        expected = run(compiler, *args)
        actual = run(bootstrap, "--check", *args)
        assert expected == actual, (name, expected, actual)

    frontend = Path(root) / "Frontend/src/main.co"
    modules = []
    for name in ("Support", "Diagnostics", "Frontend", "Backend"):
        modules.extend(("--extern", f"{name}={Path(root) / name / 'src/api.co'}"))
    result = run(bootstrap, "-C", "--stdlib", stdlib, "--c-include", Path(root) / "ThirdParty",
                 "--c-include", Path(root) / "Runtime/include", "--c-include", Path(root) / "Support/include",
                 *modules, frontend)
    assert result == (0, b"", b""), result


if __name__ == "__main__":
    main()
