# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Compare the bootstrap's checked-program lowering with the native backend."""

import subprocess
import sys
from pathlib import Path


def run(*args):
    return subprocess.run(args, capture_output=True, timeout=30)


def succeed(*args):
    result = run(*args)
    assert (result.returncode, result.stdout, result.stderr) == (0, b"", b""), (args, result)


def main():
    compiler, bootstrap, directory, stdlib = sys.argv[1:]
    root = Path(directory)
    root.mkdir()
    source = root / "main.co"
    output = root / "main.ll"
    expected = root / "native.ll"
    triple = subprocess.check_output([compiler, "--print-target"], text=True).strip()

    def compare(text, target=triple, options=(), *, obj=None):
        source.write_text(text, encoding="utf-8")
        args = ("--kind", "executable", "--src", source, "--stdlib", stdlib, *options)
        succeed(compiler, *args, "--emit", "llvm-ir", "-o", expected)
        succeed(bootstrap, "--target", target, *args, "--emit", "llvm-ir", "-o", output)
        assert expected.read_bytes() == output.read_bytes(), (text, expected.read_bytes(), output.read_bytes())
        if obj:
            reference = root / "native.o"
            actual = root / f"{obj}.o"
            succeed(compiler, *args, "--emit-object", reference)
            succeed(bootstrap, "--target", target, *args, "--emit-object", actual)
            assert reference.read_bytes() == actual.read_bytes(), (obj, target)

    # Reuse the native driver's programs, including its tests for binary16
    # rounding, wide integers, nested transfers and range endpoint overflow.
    fixtures = Path(__file__).parent
    (root / "generic_helpers.co").write_bytes((fixtures / "generic_helpers.co").read_bytes())
    driver_fixtures = (
        "generic-numeric-widths", "operator-context-values", "range-construction-context",
        "range-equality-context", "integer-bitwise", "integer-bitwise-and",
        "enum-case-payloads", "enum-number-payload", "stack-iteration", "named-array-receiver",
        "float-arithmetic-rounding", "wide-float-conversions", "stdlib-math-trig",
        "integer-decimal", "struct-default-equality",
        "array-slot-presence", "rectangular-empty-equality", "growable-struct-receivers",
        "type-metadata-constants", "enum-constants", "float-literal-precision",
        "number-type-tests", "number-class-equality", "stdlib-memory", "stdlib-random",
        "fixed-array-owner-checks", "queue-iteration", "deque-iteration",
        "growable-function-arrays", "stdlib-map", "callable-guards", "type-guards", "guard-spacing", "guard-lists",
    )

    def fixture_source(name):
        folder = fixtures.parent if name in driver_fixtures else fixtures
        return (folder / f"{name}.co").read_text(encoding="utf-8")

    object_fixtures = (
        *driver_fixtures, "bootstrap-operators", "logical-context",
        "string-size", "string-size-values", "binding-constraint-scopes",
        "binding-constraint-state", "boxed-number", "stdlib-namespace",
        "primitive-integers", "primitive-floats", "loop-jumps", "operand-exits", "stored-integer-range-loop",
        "primitive-integer", "numeric-methods", "integer-range-loop-values", "stdlib-range",
        "bootstrap-range-steps", "float-range-endpoints", "additive-integer-range-loop-values",
        "multiplicative-integer-range-loop-values", "division-integer-range-loop-values",
        "remainder-integer-range-loop-values",
        "enum-comparisons", "enum-payload-narrowing", "enum-aggregate-copy", "nullable-enum-values", "value-type-tests",
        "fixed-array-iteration-values", "growable-scalar-array-values", "stdlib-text", "stdlib-input",
        "stdlib-format", "stdlib-console",
        "fixed-array-iteration", "growable-array-traversal", "growable-scalar-arrays",
        "immutable-struct", "mutable-struct", "nested-struct", "array-of-structs", "array-of-struct-values",
        "nullable-integer", "nullable-float", "nullable-boolean", "nullable-character",
        "nullable-struct", "guarded-struct-field", "struct-range-fields", "struct-range-field-values",
        "nullable-integer-range", "nullable-integer-range-equality", "nullable-fixed-array",
        "nullable-fixed-array-equality", "fixed-array-nullable-equality", "growable-nullable-cells",
        "fixed-array-fields", "nullable-fixed-array-fields", "rectangular-array", "rectangular-array-write",
        "rectangular-array-iteration", "rectangular-array-equality", "growable-rectangular-array",
        "rectangular-array-values", "rectangular-array-write-values", "rectangular-array-equality-values",
        "nullable-array-rows",
        "nullable-array-row-values", "growable-nullable-rows", "guarded-array-mutations",
        "growable-struct-cells", "enum-growable-payload",
        "managed-array-cells", "mixed-array-fields", "bootstrap-strings", "bootstrap-generics", "bootstrap-results",
        "nullable-growable-array-fields", "bootstrap-classes", "class-array-copy",
        "class-constructor-arguments", "method-dispatch", "active-states", "bootstrap-states",
        "class-lifetime", "stdlib-collections", "stdlib-io", "stdlib-file-write",
        "stdlib-path-directory", "stdlib-path-entries",
    )
    for name in (
        *object_fixtures, "conditional-values", "while-loops", "do-while-loops", "integer-range-loop",
        "integer-range-membership", "integer-range-equality", "fixed-array", "fixed-array-write",
        "fixed-array-equality", "fixed-array-scalar-equality", "growable-array", "growable-array-mutations",
        "increment-integer-range-loop", "decrement-integer-range-loop",
        "inclusive-integer-range-loop", "assignment-integer-range-loop",
        "additive-integer-range-loop", "subtractive-integer-range-loop",
        "multiplicative-integer-range-loop", "division-integer-range-loop",
        "remainder-integer-range-loop",
    ):
        obj = name if name in object_fixtures else None
        compare(fixture_source(name), obj=obj)

    # Both views dispatch to Better even with Base listed first. Its private
    # helper must be called directly, even when Example defines the same name.
    compare("""
        typedef<interface> Base { pub mt<int> pick() = default (1); }
        typedef<interface> Better : Base {
            mt<int> answer() = default (42);
            pub mt<int> pick() = default { return self.answer(); }
        }
        typedef<interface> Needs { pub mt<int> pick(); }
        typedef<class> Example : Base, Better, Needs {
            pub Example(int tag) : () {}
            pub mt<int> answer() = 0;
        }
        fn<int> fromBase(Base value) = value.pick();
        fn<int> fromNeeds(Needs value) = value.pick();
        pub fn<int> main() {
            Example item := Example::new(0);
            int result := if (fromBase(item) == 42) fromNeeds(item) else 0;
            item::delete;
            return result;
        }
    """, obj="interface-defaults")

    # Only plus and twice share a specialization of keep.
    compare("""
        fn<int> plus(int n) = n + 1;
        fn<int> twice(int value) = value * 2;
        fn<bool> positive(int n) = n > 0;
        fn<int> number(bool flag) = if (flag) 42 else 0;
        fn<T> keep<T>(T fnValue) = fnValue;
        pub fn<int> main() {
            def a := keep(plus);
            def b := keep(twice);
            def c := keep(positive);
            def d := keep(number);
            return d(c(a(0)) && b(21) == 42 && a(21) == 22);
        }
    """, obj="callback-signatures")
    compare("""
        typedef<class> Pair<A, B>(pub A first, pub B second) {}
        pub fn<int> main() {
            def inner := Pair<int, bool>::new(42, true);
            def outer := Pair<string, Pair<int, bool>>::new("a", inner);
            bool same := outer::type::str == "Pair<string, Pair<int, bool>>";
            outer::delete;
            inner::delete;
            return if (same) 42 else 1;
        }
    """, obj="nested-type-name")

    # Compare the full 65,536-bit specializations without running the
    # target's wide integer legalization for every IR comparison.
    wide = (fixtures.parent / "stdlib-random-wide.co").read_text(encoding="utf-8")
    compare(wide)
    # Only the product buffer can exceed the source integer width limit.
    wide_step = """
        fn<int> main() {
            int visits = 0;
            for (int<65536> n <- 1..=4; n *= 2) visits++;
            return visits;
        }
    """
    compare(wide_step)

    # A direct overload still wins when each argument needs a conversion.
    compare("""
        fn<int> take(bool a, bool b, bool c, bool d, bool e, bool f) = 42;
        fn<int> take(int... numbers) = 3;
        fn<int> main() = take(1, 2, 3, 4, 5, 6);
    """)
    compare("""
        fn<int> size(int[2]... rows) = rows::size -> int;
        fn<int> main() {
            int[2] row = [1, 2];
            return size() + size(row) * 10 + size([row, row]);
        }
    """)
    compare("""
        using std::format;
        fn<int> main() = if (std::format("%i:%s", ([1, "β"])) == "1:β") 42 else 1;
    """)

    # The owning list checker mutates an array inside an indexed struct
    # field. Validate the enclosing struct borrow before each reload.
    compare("""
        typedef<struct> Row { pub int[] items, pub int total; }
        typedef<struct> Table {
            pub Row[] rows;
            pub mt edit(usize i) {
                rows[i].items = [];
                rows[i].items.append(40);
                rows[i].items[0] += 1;
                rows[i].total += rows[i].items.removeAt(0);
                rows[i].total++;
            }
        }
        pub fn<int> main() {
            Table table = {[{[], 0}]};
            table.edit(0);
            return table.rows[0].total;
        }
    """, obj="projected-borrow")

    # Validate the owner before reloading a nested cell. A call can
    # invalidate both the owner and a proof about its nullable field.
    receiver = """
        typedef<struct> Row { pub int n, pub int[] cells; }
        typedef<class> Bag(pub def<Row[]> rows, pub def<Row?> cached) {
            pub Bag(Row row) : ([row], row) { cached = row; }
            pub mt<int> read(int index) = rows[index].n;
            pub mt update() {
                rows[0].n += 1;
                rows[0].cells[0] = rows[0].n;
            }
        }
        fn clear(Bag bag) { bag.cached = null; }
        fn<int> erase(Bag bag) { bag::delete; return 0; }
        fn<int> value(Row? item) = if (item != null) item.n else 0;
        pub fn<int> main(string[] args) {
            Row item = {40, [0]};
            Bag bag = Bag::new(item);
            bag.cached = item;
            clear(bag);
            if (value(bag.cached) != 0) return 2;
            if (args::size != 0) {
                if (args[0] == "argument") return bag.read(erase(bag));
                bag.rows[0].n = erase(bag);
                return 3;
            }
            bag.update();
            bag.rows[0].n++;
            int total = 0;
            Row? view = item;
            while (view != null && view.n == 40) {
                if (total != 0) return 4;
                total = bag.rows[0].cells[0] + 1;
                view = bag.cached;
            }
            return if (bag.read(0) == total) total else 5;
        }
    """
    compare(receiver, obj="receiver")

    # The module directory index iterates immutable arrays after a null
    # check. Testing whether to copy the buffer must not emit an address.
    guarded_loop = """
        fn<int[]?> values(bool present) {
            if (present) return [19, 23];
            return null;
        }
        fn<int> total(bool present) {
            int[]? items := values(present);
            if (items == null) return 0;
            int sum = 0;
            for (def n <- items) sum += n;
            return sum;
        }
        pub fn<int> main() = total(false) + total(true);
    """
    compare(guarded_loop, obj="guarded-loop")

    # Reachability does not remove the effects of a test. The integer
    # storage fixture's check() has no trailing return on either target.
    storage = (fixtures.parents[1] / "Semantic/integer-storage.co").read_text(encoding="utf-8") + """
        fn<bool> step(int& n) { n++; return false; }
        pub fn<int> main() {
            int n = 40;
            if (step(n) || true) return n + check();
        }
    """
    compare(storage, obj="integer-storage")

    # Mix pending transfers with ordinary arguments. An interrupted call
    # leaves its cells with the caller. A completed call forwards the
    # original array and its borrows, even through a conditional return.
    compare("""
        using std::memory;
        using namespace std;
        fn<int[]> choose(bool keep, int[] a) = if (keep) move(a) else new([0]);
        fn<int> add(int first, int second ?: first) = first + second;
        fn<int> stop(bool early) = add(new(1), if (early) { return 21; } else 0);
        pub fn<int> main() {
            int[] data = (new([1]));
            int& first = data[0];
            int[] result = choose(true, move((data)));
            result[0] += 20;
            int copy := first;
            free(result);
            if (stop(true) != copy) return 1;
            return add(new(copy));
        }
    """, obj="heap-transfer")
    compare("""
        using std::memory;
        fn<int> supply() {
            int x |0..=42| = new(41);
            int y = std::move(x);
            y = 42;
            return std::move(y);
        }
        pub fn<int> main() = supply();
    """, obj="heap-entry")

    # Equal values can have different bounds. Grouping preserves a
    # binding, while an arithmetic expression or a plain copy drops it.
    compare("""
        using std::numeric;
        fn<bool> bounded(Number v) = v is std::Constrained;
        fn<Number?> pick(bool flag) {
            int x |0..4| := 2;
            int y |1..8| := 2;
            int copy := x;
            if (bounded(copy) || bounded(x + 0) || !(x)::Constrained::accepts(0)) return null;
            return if (flag) (x) else y;
        }
        pub fn<int> main() {
            Number? a = pick(true);
            Number? b = pick(false);
            if (a == null || b == null) return 1;
            if (a != b || !a::accepts(0) || b::accepts(0)) return 2;
            return if (!a::accepts(7) && b::accepts(7)) 42 else 3;
        }
    """, obj="boxed-bounds")
    compare("""
        using std::numeric;
        typedef<interface> Readable { pub mt<int> read(); }
        typedef<class> Reading : Number, Readable {
            pub Reading(int tag) : () {}
            pub default state<void> Idle;
            pub state Constrained;
            pub mt<int> read() = 42;
        }
        fn<int> read(Number? x) {
            if (!(x is Readable)) return 1;
            return x.read();
        }
        pub fn<int> main() {
            Reading item := Reading::new(1);
            item -> Constrained({0, 4, false});
            int value := if (item is std::Constrained) read(item) else 2;
            item::delete;
            return value;
        }
    """, obj="number-interface")

    # Only the first payload supplies SIZE. Checking the entire case on
    # demand would incorrectly make First.copy a dependency of SIZE.
    compare("""
        fn shape(int[SIZE] row) {}
        const int SIZE = Choice.First.code;
        const bool FLAG = Choice.Second.active;
        typedef<enum> Choice(pub int code, pub int copy, pub bool active = 42) {
            pub First(2, SIZE), pub Second(3, 4);
        }
        const int COPY = Choice.First.copy;
        pub fn<int> main() = if (FLAG && COPY == 2) 42 else 0;
    """, obj="enum-order")

    # The index replaces the entire array. The captured row must still
    # own its original buffer when the selected cell is copied out.
    compare("""
        typedef<struct> Row { pub int[] cells; }
        fn<int> main() {
            Row[1] batch = [{[42]}];
            Row selected := batch[if (true) { batch = [{[11]}]; 0; } else 0];
            return if (selected.cells == [42]) 42 else 11;
        }
    """, obj="array-capture")

    # An embedded descriptor and its tagged child share the fixed extents.
    # Empty rows compare their tags without reading any cells.
    compare("""
        typedef<struct> Grid { pub int[2]?[1]?[2] rows; }
        fn<int> main() {
            int[2]?[0] a := [[], null];
            int[2]?[0] b := [[], null];
            int[]?[] c = a;
            if (a != b || c != b || c == [null, []]) return 1;
            Grid g = {[null, [[0, 42]]]};
            def saved := g;
            g.rows[1] = null;
            if (g.rows == saved.rows || saved.rows[1] == null || saved.rows[1][0] == null) return 2;
            return saved.rows[1][0][1];
        }
    """, obj="embedded-rows")

    # When the guard is on the parent, a mutation still targets the
    # stored array or fixed cell. A missing parent skips the argument.
    compare("""
        typedef<struct> Cell {
            pub int value;
            pub mt bump() { value++; }
        }
        typedef<struct> Bag { pub int[] items, pub Cell[1] fixed; }
        typedef<class> Box(pub def<int[]> items);

        fn<int> check(Bag? bag, Box? box) {
            int reads = 0;
            int value = { reads++; return 42; };
            bag?.items.append(value);
            bag?.fixed[0].bump();
            box?.items.append(value);
            if (bag == null || box == null) return reads;
            if (reads != 2 || bag.items != [42] || box.items != [42]) return 1;
            return bag.fixed[0].value;
        }

        pub fn<int> main() {
            if (check(null, null) != 0) return 2;
            Box b := Box::new([]);
            int result := check({[], [{41}]}, b);
            b::delete;
            return result;
        }
    """, obj="guarded-array-fields")

    # Keep argument order through an exit. The body, later arguments
    # and default would all require an unrepresentable enum field.
    compare("""
        using std::system;
        using std::console;
        using namespace std;
        typedef<enum> Mode(pub int[0xffffffff][0xffffffff]? values = null) { pub On; }
        fn<int> mark(int n) { println(n); return n; }
        fn<int> read() = if (Mode.On.values == null) 42 else 0;
        fn<int> pick(int a, int b, int c, int d ?: read()) = read();
        pub fn<int> main() = pick(c = mark(1), a = exit(0), b = read());
    """, obj="exiting-argument")
    compare("""
        using std::system;
        using std::console;
        using namespace std;
        fn<int> first() { println(2); return 19; }
        pub fn<int> main() = exit(first(), exit(0));
    """, obj="nested-exit")

    # A default that exits must run before the allocation. The diagnostic
    # uses the location of exit in the constructor declaration.
    compare("""
        using std::system;
        using namespace std;
        typedef<class> Ticket { pub Ticket(int n ?: exit(7)) : () {} }
        fn<int> main() { Ticket::new(); return 0; }
    """)
    # Only one path deletes the receiver. The field read still needs its runtime check.
    compare("""
        typedef<class> Item(pub int value);
        fn<int> read(Item item, bool remove) {
            def alias = item;
            if (remove) item::delete;
            return alias.value;
        }
        pub fn<int> main(string[] args) = read(Item::new(42), args::size != 0);
    """, obj="conditional-delete")

    # The next iteration must check a receiver deleted through an alias.
    compare("""
        typedef<class> Item { pub mt<int> read() = 42; }
        fn erase(Item alias) { alias::delete; }
        fn<int> main() {
            def item = Item::new();
            for (def i <- 0..2) { item.read(); erase(item); }
            return 0;
        }
    """)

    # A branch can leave the function before a payload reaches object_enter.
    compare("""
        typedef<class> Box { pub state<int> Loaded; }
        fn<int> main() {
            def box = Box::new();
            box -> Loaded(if (true) { box::delete; return 42; } else 0);
            box::delete;
            return 1;
        }
    """)
    compare("""
        typedef<class> Box { pub state<int> Loaded { pub mt<int> read() = state; } }
        fn<int> main(string[] args) {
            def box = Box::new();
            if (args::size == 0) box -> Loaded(42);
            int result = box::read();
            box::delete;
            return result;
        }
    """)

    # Only reachable calls should pull the directory runtime into the module.
    compare("""
        using std::paths;
        using namespace std;
        pub fn<int> main() = twice(plus(10));
        fn<int> plus(int x) = x + 11;
        fn<int> twice(int x) = x + x;
        fn<int> unused(int n) { pathOf("").isDirectory(); return n; }
    """)
    assert b"cloth_rt_path_directory_status" not in output.read_bytes()
    compare("""
        using std::paths;
        using namespace std;
        fn<int> main() = f(42);
        fn<T> f<T>(T x) { pathOf("").isDirectory(); return x; }
    """)
    compare("""
        using std::paths;
        using namespace std;
        fn<int> main() { pathOf("").isDirectory(); return 42; }
    """)
    compare("fn<int> main() = f(42); fn<T> f<T>(T x) { def t = x::type; return x; }")
    compare("fn<int> main() = width(int<42>::type); fn<int> width(typeinfo t) = t::width -> int;")
    compare('fn main() { string s = "x"; }')
    compare('typedef<struct> P { pub int n, pub string s; } fn<int> main() { P p = {42, "s"}; return p.n; }')
    compare("""
        fn<int> main() {
            string a = "a" + "b";
            string b = #"{a}{if (true) { a = ""; 1; } else 0}";
            return if (b == "ab1" && ("é" + "😀")::size == 2) 42 else 0;
        }
    """)
    compare("""
        fn<int> main() {
            int[][] grid = [[1, 2], [3, 4]];
            char[2] letters = ['λ', 'z'];
            return if (#"{grid} {letters}" == "[[1, 2], [3, 4]] [λ, z]") 42 else 0;
        }
    """)
    compare("fn<int> main() = f(21) + f(true); fn<int> f(int n) = n; fn<int> f(bool b) = 21;")
    compare("fn<int> main() = f(); fn<int> f(int i ?: 42) = i;")
    compare("fn<T> pick<T>(T x, T y ?: x, T z ?: y) = z; fn<int> main() = pick(42);")
    compare("""
        typedef<class> Product(pub int value) {
            pub Product(int x, int y) : (x + y) {}
            pub Product(string label) : (0) {}
        }
        fn<T> build<T: new(int first ?: 21, int second ?: first)>() = T::new();
        fn<int> main() {
            def item = build<Product>();
            int value = item.value;
            item::delete;
            return value;
        }
    """)
    compare("""
        fn<bool,bool> flags(int x) = x, 0;
        fn<int> main() { def a, b = flags(1); return if (a && !b) 42 else 0; }
    """)
    compare("""
        fn<int,int> values(int n) { return n, if (n == 1) { return 2, 40; } else 0; }
        fn<int> main() { def a, b = values(1); return a + b; }
    """)
    compare("""
        fn<int> main() {
            int a, int b = 0, if (true) { return 42; } else { return 1; };
            return a;
        }
    """)
    compare("""
        fn<int> main() {
            int n = 40;
            int value, string _, bool ok = { n++; return n, "a" + "b", true; };
            void step = { ok; return; };
            step;
            return value;
        }
    """)
    compare("fn<int> count(int... args) = args::size -> int; fn<int> main() = count() + 42;")
    compare("fn<int> main() = diff(right=2, left=44); fn<int> diff(int left, int right) = left - right;")
    compare("fn<int> main() { int x = 40; if (x == 40) { int x = 0; x = x + 1; } return x + 2; }")
    compare("fn<int> main() = f(-4); fn<int> f(int n) { if (n > 0) return 0; else return -n + 38; }")
    compare("fn main() { done(); } fn done() { return; }")
    compare("fn<int<8>> main() = 42;")
    compare("fn<int<128>> main() = 42;")
    compare("fn<int> main() = if (matches('*')) 42 else 0; fn<bool> matches(char ch) = ch == '*';")
    compare("""
        fn<int> main() = even(4);
        fn<int> even(int n) = if (n == 0) 42 else odd(n - 1);
        fn<int> odd(int n) = if (n == 0) 0 else even(n - 1);
    """)
    compare("""
        fn<int> main() = bits(24, 2);
        fn<int> bits(int x, int<8> n) {
            x <<= n;
            x ^= 7;
            x |= 1;
            x &= 127;
            return (~x) >> n;
        }
    """)
    compare("""
        fn<int> main() = f(20, 4) -> int;
        fn<unsigned int> f(unsigned int x, unsigned int y) = (x / y + x % y) >> 1;
    """)
    compare("fn<int> main() = f(-42, 5); fn<int> f(int x, int y) = x / y - x % y;")
    compare("""
        fn<int> main() = f(2, 4.0) -> int;
        fn<float<64>> f(int x, float<64> y) = (x -> float<64>) ** y % 6.0;
    """)
    compare("""
        fn<int> main() = f(4.5, 3.0) -> int;
        fn<float> f(float x, float y) = if (x != y && x > y) -x * 2.0 + y / 2.0 else 0.0;
    """)
    compare("""
        fn<int> main() = (f(36893488147419103232.0) >> 65) -> int;
        fn<unsigned int<256>> f(float<64> x) = x -> unsigned int<256>;
    """)
    compare("fn<int> main() = if (true) { return 42; } else 0;")
    compare("fn<int> main() { int n = 10; n += if (n > 0) { n = 40; 32; } else 2; return n; }")
    compare("fn main() { while (true) {} }")
    compare("fn<int> main() { while (true) { if (false) break; return 42; } }")
    compare("fn<int> main() { do { if (false) continue; return 42; } while (false); }")
    compare("""
        fn<int> main() {
            int i = 0;
            while (true) {
                i++;
                int q = if (i > 3) { break; } else if (i < 3) { continue; } else 42;
                return q;
            }
            return 1;
        }
    """)
    compare("""
        fn<int> main() {
            int s = 0;
            for (def i <- 0..=3) {
                int x = 0;
                while (true) { x++; if (x > i) break; if (x == 1) continue; s += x; }
            }
            return s;
        }
    """)
    compare("fn<int> main() { for (def i <- 1..3) return i; return 20; }")
    compare("fn<int> main() { int s = 0; for (int<8> i <- 125..=127) s++; return s; }")
    compare("fn<int> main() { int s = 0; for (def i <- 1..9; i <<= 1) s += i; return s; }")
    compare("""
        fn<float> promote(float<16> a, int b) = (a + b) + (b + a);
        fn<int> main() {
            int visits = 0;
            for (float n <- 0.0..=2.0; n += 1) visits++;
            return if (visits == 3 && promote(0.5, 1) == 3.0) 42 else 3;
        }
    """)
    compare("""
        fn<int> main() = f(1.0, 3.0);
        fn<int> f(float x, float y) { int s = 0; for (def i <- x..y; i += 0.5) s++; return s; }
    """)
    for width in ("32", "64"):
        options = ("--target-bits", width)
        target = run(compiler, "--print-target", *options)
        if target.returncode == 0:
            arch = target.stdout.decode().strip()
            compare("fn<isize> main() = 42;", arch, options)
            compare("fn<isize> main() = f(84, 1); fn<isize> f(isize x, int n) = x >> n;", arch, options)
            if arch != triple:
                compare(wide, arch, options)
                compare(wide_step, arch, options)
                compare(receiver, arch, options, obj=f"receiver-{width}")
                compare(guarded_loop, arch, options, obj=f"guarded-loop-{width}")
                compare(storage, arch, options, obj=f"integer-storage-{width}")
                for name in object_fixtures:
                    compare(fixture_source(name), arch, options, obj=f"{name}-{width}")

    helper = root / "maths.co"
    helper.write_text("pub fn<int> plus(int x, int y) = x + y;", encoding="utf-8")
    compare("using maths: plus; fn<int> main() = plus(40, 2);")
    for path in (source, helper):
        before = path.read_bytes()
        result = run(bootstrap, "--emit-object", path, source)
        assert result.returncode == 1 and result.stderr.startswith(b"[C0014]"), result
        assert path.read_bytes() == before

    counter = """
        typedef<struct> Counter {
            pub int n;
            pub mt<int> add(int x) { n += x; return n; }
        }
    """
    # A failed compilation leaves the last good output intact.
    saved = output.read_bytes()
    source.write_bytes((fixtures / "c-interop/wrong.co").read_bytes())
    result = run(bootstrap, "--stdlib", stdlib, "--c-include", fixtures / "c-interop",
                 "--emit", "llvm-ir", source, "-o", output)
    assert result.returncode == 1 and b"[C4041]" in result.stderr and b"C signature mismatch" in result.stderr, result
    assert output.read_bytes() == saved
    for text, code in (
        ("fn<int> other() = 42;", "C3034"),
        ("fn<int> main() = 42; fn<int> main(int i) = i;", "C3035"),
        ("fn<int> main(int i) = i;", "C3036"),
        ("fn<bool> main() = true;", "C3037"),
        ("fn<int,int> main() = 1, 2;", "C3037"),
        ("fn<int,int> pair() = 1, 2; fn main() { def a, b, c = pair(); }", "C3057"),
        ("fn<int> main() = 42; fn<int> unused() = missing();", "C3020"),
        ('fn<int> status(string p) = intrinsic "io.path.directory_status"; fn main() {}', "C3136"),
        ("fn main() {} fn grow<T>() = grow<T[]>();", "C3115"),
        ("""
            typedef<struct> Box<T> {
                pub int value;
                pub mt grow() {
                    Box<T[]> next = {1};
                    next.grow();
                }
            }
            fn main() { Box<int> box = {1}; box.grow(); }
        """, "C3115"),
        ('fn main() { string s = "x"; s += 1; }', "C3007"),
        ('fn main() { "λ".charAt("x"); }', "C3049"),
        ('fn main() { "a".split(0); }', "C3049"),
        ('fn main() { "a".substring(0); }', "C3023"),
        ('fn main() { "a".charAt(index=0); }', "C3065"),
        ('fn main() { "a".charAt<int>(0); }', "C3109"),
        ("fn main() { string? s = null; s.charAt(0); }", "C3071"),
        ("fn main() { string? s = null; def n = s::size; }", "C3062"),
        ("fn main() { def n = string::size; }", "C3044"),
        ("fn<int> main() = 2 ** -1;", "C3018"),
        ("fn<int> main() = 3 % 0;", "C3050"),
        ("fn<int> main() = -2147483648 / -1;", "C3051"),
        ("fn<int> main() = 12 << 32;", "C3149"),
        ("fn<int> main() { int<8> x = 32; x <<= 12; return x -> int; }", "C3149"),
        ("fn<int> main() = (1.5 & 2.5) -> int;", "C3007"),
        ("fn<int> main() { int[2] a := [1,2]; a[0] = 42; return a[0]; }", "C3002"),
        ("fn<int> main() { def r := 0..1; r.end++; return r.end; }", "C3002"),
        ("typedef<struct> P { pub int n; } fn<int> main() { P p := {0}; p.n += 2; return p.n; }", "C3002"),
        ("typedef<struct> P { pub int n; } fn<int> main() { P p = {42}; return p.x; }", "C3079"),
        ("typedef<struct> P { pub int n; } fn<int> main() { P p = {40, 1}; return p.n; }", "C3081"),
        ("typedef<struct> P { pub mt bad() { P p = {}; self = p; } } fn<int> main() = 0;", "C3022"),
        ("fn<int> main() { int[3] a = [1,2]; return a[0]; }", "C3038"),
        ("fn<int> main() { int[][] a = [[1,2],[3]]; return 0; }", "C3038"),
        ("fn<int> main() { int[]?[] rows = [null, [42], [1, 2]]; return 42; }", "C3038"),
        ("""
            const usize SLOT = 1;
            fn<int> main() {
                int?[] values = [null, 42];
                if (values[SLOT] == null) return 0;
                values.insert(SLOT + 0, null);
                return values[1] + 1;
            }
        """, "C3062"),
        ("""
            typedef<struct> Grid { pub int[][]? rows; }
            fn<int> read(Grid g) {
                if (g.rows == null) { Grid g = {null}; g.rows = [[42]]; }
                return g.rows[0][0];
            }
            fn<int> main() = read({null});
        """, "C3039"),
        ("fn<int> main() { int[][] a = [[1,2]]; a[0].append(3); return 0; }", "C3107"),
        ("fn<int> main() { int[] a = [1,2]; int[3] b = a; return b[0]; }", "C3038"),
        ("fn<int> main() { int[] a = [1,2]; a.clear(); int[2] b = a; return b[0]; }", "C3038"),
        ("fn<int> main() { def a = [1,2]; a.append(42); return a[2]; }", "C3107"),
        ("fn<int> main() { int[] a = []; int n = 2; a.reserve(n); return 1; }", "C3049"),
        ("fn<int> main() { int[] a = [1]; a.append(1.5); return a[0]; }", "C3049"),
        ("fn<int> main() { int? x = null; return x + 1; }", "C3062"),
        ("typedef<struct> P { pub int x; } fn<int> main() { P? p = null; return p.x; }", "C3062"),
        (counter + """
            fn<int> main() {
                Counter?[] a = [{40}];
                return a[0]?.add(if (true) { a.clear(); 2; } else 1) ?: 0;
            }
        """, "C3062"),
        (counter + """
            fn<int> main() {
                Counter?[] a = [{40}];
                int i = 0;
                return a[i]?.add(if (true) { a[0] = null; 2; } else 1) ?: 0;
            }
        """, "C3062"),
        ("fn main() { int[]? a = [1]; a?.append(if (true) { a = null; 42; } else 1); }", "C3062"),
        ("fn<int> main() { int x = 42; return x ?: 1; }", "C3063"),
        ("fn<int> main() = if (null == null) 42 else 0;", "C3064"),
        ("fn<int> main() { int x = 1; return if (x == null) 0 else 42; }", "C3064"),
        ("fn<int> main() { def r = 1..3; return if (1.5 : r) 1 else 0; }", "C3070"),
        ("fn<int> main() { Range<int<8>> r = 1..4; int i = 3; return if (i is r) 1 else 0; }", "C3070"),
        ("fn<int> main() { def r = 1..4; return if (r : 3) 1 else 0; }", "C3070"),
        ("fn<int> main() { def r = 1..2.5; return 0; }", "C3139"),
    ):
        source.write_text(text, encoding="utf-8")
        result = run(bootstrap, "--stdlib", stdlib, "--emit", "llvm-ir", source, "-o", output)
        assert (result.returncode, result.stdout) == (1, b""), result
        assert result.stderr.startswith(f"[{code}]".encode()), (text, result)
        assert output.read_bytes() == saved
        if code in (
            "C3018", "C3022", "C3023", "C3037", "C3038", "C3039", "C3044", "C3049", "C3050", "C3051", "C3057", "C3062",
            "C3063", "C3064", "C3065", "C3070", "C3071", "C3079", "C3081", "C3107", "C3109", "C3136", "C3139", "C3149",
        ):
            native = run(compiler, "--stdlib", stdlib, "--kind", "executable", "--src", source)
            assert (native.returncode, native.stderr) == (1, result.stderr), (text, native, result)

    # Link and run the resulting objects in the lit fixture. The short-circuit
    # path must skip bad(0), and continue must still advance both loops.
    compare("""
        fn<int> main() {
            int total = 0;
            for (def i <- 8..0; i -= 2) {
                if (i == 4) continue;
                total += i;
            }
            int n = 0;
            do {
                n++;
                if (n == 2) continue;
                total += n;
            } while (n < 3);
            while (true) {
                total <<= 1;
                break;
            }
            return if (total == 40 || bad(0)) total + (2.5 -> int) else 0;
        }
        fn<bool> bad(int n) = 42 / n == 0;
    """, obj="control")
    compare("fn<int> main() = f(0); fn<int> f(int n) = 42 / n;", obj="zero")
    compare("fn<int> main() = f(-2147483648, -1); fn<int> f(int a, int b) = a % b;", obj="overflow")
    compare("fn<int> main() = f(-1); fn<int> f(int n) = 1 << n;", obj="shift")
    compare("fn<int> main() = f(-1); fn<int> f(int n) = 2 ** n;", obj="power")
    compare("fn<int> main() = f(0.0); fn<int> f(float n) = (n / n) -> int;", obj="cast")
    compare("fn<int> main() { int s = 0; for (def i <- 0..5; i += s) {} return s; }", obj="stall")
    compare("""
        fn<int> main() = f(0.0);
        fn<int> f(float n) { int s = 0; for (def i <- 0.0..1.0; i += 1.0 / n) s++; return s; }
    """, obj="step")

    compare("""
        fn<int> main() {
            def r = bounds(12, 31);
            r.start += 1;
            r.end--;
            r.inclusive = true;
            if (r == 13..=30 && 30 : r) return r.start + r.end - 1;
            return 0;
        }
        fn<Range<int>> bounds(int a, int b) = a..b;
    """, obj="bounds")
    compare("""
        fn<int> main() {
            Range<int<8>> r = 10..=30;
            int<8> x = 20;
            return if (x is r && x : 10..=30 && 10..=30 == x && 20 is 10..=30) 42 else 0;
        }
    """)
    compare("""
        fn<int> main() {
            Range<int<8>>[] spans = [bounds()];
            if (0 : 0..spans::size && 42 : spans[0] && 42 == bounds()) return 42;
            return 0;
        }
        fn<Range<int<8>>> bounds() = 40..43;
    """)
    # A temporary returned from a step expression is released on every step.
    compare("""
        fn<int> main() { int s = 0; for (def i <- 0..3; i += get()[0]) s += 14; return s; }
        fn<int[]> get() = [1];
    """)
    compare("""
        fn<int> main() = total(15..=13);
        fn<int> total(Range<int> r) { int sum = 0; for (def i <- r; i--) sum += i; return sum; }
    """)
    compare("""
        fn<int> main() = get(make(42), 1);
        fn<int[2]> make(int n) = [7, n];
        fn<int> get(int[2] xs, int i) = xs[i];
    """)
    compare("""
        fn<int> main() {
            Range<int>[] spans = [1..3, 13..=15];
            def saved := spans;
            spans[0].start = 2;
            if (saved == spans) return 0;
            int sum = 0;
            for (def i <- spans[1]) sum += i;
            return sum;
        }
    """, obj="ranges")
    compare("""
        fn<int> main() {
            int[] xs = [1, 2, 3, 4];
            int s = 0;
            for (def i <- xs) {
                int[] row = [i];
                if (i == 1) continue;
                if (i == 4) break;
                s += row[0];
            }
            return s + 37;
        }
    """, obj="cleanup")
    compare("""
        fn<int> main() { int[] a = choose(false); return a[0]; }
        fn<int[]> choose(bool b) { int[] a = [1]; int[] c = [42]; return if (b) a else c; }
    """, obj="choose")
    compare("""
        fn<int> main() { int[] a = [1, 2]; int[] b := change(a); return b[1] + a[1]; }
        fn<int[]> change(int[] xs) { xs[1] = 40; return xs; }
    """, obj="copy")
    # Each specialization needs its own field layout and equality operator.
    compare("""
        typedef<struct> Box<T> { pub T value; }
        typedef<struct> Pair<T> { pub Box<T> left, pub T right; }
        fn<Pair<int>> make(int x) = {{x}, 2};
        fn<int> sum(final Pair<int> p) = p.left.value + p.right;
        fn<int> main() {
            Pair<int> a = make(40);
            def b := a;
            a.left.value += a.right;
            Pair<bool> flags = {{true}, false};
            return if (flags.left.value && a != b && a == a) sum(b) else 0;
        }
    """, obj="struct-equality")
    compare("""
        typedef<struct> Record { pub bool b, pub int x, pub int y; }
        fn<int> mark(int x) = x;
        fn<int> stop(bool early) {
            Record p = {mark(7), if (early) { return 42; } else { return 1; }, mark(99)};
        }
        fn<int> main() = stop(true);
    """)
    compare("""
        typedef<struct> Empty {}
        fn<Empty> make() = {};
        fn<int> main() { Empty a = make(); return if (a == make()) 42 else 0; }
    """)
    compare("""
        typedef<struct> Counter {
            pub int n;
            pub mt<int> add(int x) { self.n += x; return n; }
        }
        fn<int> main() {
            Counter a = {38};
            a.add(2);
            def b := a;
            return if (b.add(2) == 42 && b.n == 40) a.n + 2 else 0;
        }
    """, obj="struct-method")
    compare("""
        typedef<struct> P { pub int a; pub operator ==(P other, self) = a > other.a; }
        fn<int> main() { P x = {40}; P y = {42}; return if (x == y) 42 else 0; }
    """)
    # The middle index exits before the last index or update can run.
    compare("""
        fn<int> index() = 0;
        fn<int> update(bool stop) {
            int[1][1][1] grid = [[[1]]];
            grid[index()][if (stop) { return 42; } else { return 7; }][index()]++;
        }
        fn<int> main() = update(true);
    """, obj="exiting-array-update")

    # Mutable fixed-array fields need independent storage in every cell.
    compare("""
        typedef<struct> Row { pub int[2] cells; }
        fn<Row> edit(Row r) { r.cells[1]++; return r; }
        fn<int> main() {
            Row[2] a = [{[1, 40]}, {[2, 8]}];
            Row[2] copy = a;
            if (copy != a) return 0;
            a[0] = edit(a[0]);
            a[0].cells[1] += 1;
            return if (copy[0].cells[1] == 40 && copy != a) a[0].cells[1] else 0;
        }
    """, obj="struct-copy")
    compare("""
        typedef<struct> S { pub int a; }
        typedef<struct> P { pub S s; }
        fn<int> main() {
            P[] a = [{{40}}];
            a[0].s.a += if (true) { a.reserve(42); a[0] = {{1}}; 2; } else 0;
            return a[0].s.a;
        }
    """, obj="struct-reallocate")
    # Owned fields must survive an independent copy, a parameter, a return
    # and early exits from the generated fieldwise equality operator.
    compare("""
        typedef<struct> Row { pub int[] cells; }
        typedef<struct> Box { pub Row row; }
        fn<Row> edit(Row r) { r.cells.append(2); return r; }
        fn<int> main() {
            Box a = {{[40]}};
            def b := a;
            if (a != b) return 0;
            a.row = edit(a.row);
            if (a == b) return 0;
            return a.row.cells[1] + b.row.cells[0];
        }
    """, obj="struct-buffers")
    compare("""
        typedef<struct> Box<T> { pub T a; }
        fn<int> main() { Box<int[]> b = {[42]}; def c = b; b.a.clear(); return c.a[0]; }
    """)
    compare("""
        typedef<struct> Row { pub int[] cells; }
        fn<Row> get(bool a) {
            Row r = {[42]};
            Row s = {[1]};
            def b = if (a) r else s;
            r.cells.clear();
            return b;
        }
        fn<int> main() = get(true).cells[0];
    """)
    compare("""
        typedef<struct> Row {
            pub int[] cells;
            pub mt<int> edit() { cells[0] += 2; return cells[0]; }
        }
        fn<int> main() { Row a = {[40]}; return a.edit(); }
    """)
    compare(counter + """
        fn<int> main() { Counter[] a = [{40}]; a[0].add(2); return a[0].n; }
    """, obj="struct-borrow")
    compare(counter + """
        fn<int> main() {
            Counter[] a = [{40}];
            return a[0].add(if (true) { a.clear(); 2; } else 1);
        }
    """, obj="struct-invalidated")
    # Presence is independent of payload bits. Exercise reads after
    # narrowing, guarded side effects and ownership across call boundaries.
    compare("""
        fn<int?> truncate(final float? x) = x -> int?;
        fn<float?> widen(int x) = x -> float?;
        fn<int, int> bump(int& n) { n++; return n, n; }
        fn<int> main() {
            int seed = 39;
            bump(seed) -> void;
            if (widen(seed) != 40.0) return 0;
            int? missing = truncate(null);
            if (missing != null) return 0;
            int? value = truncate(40.5);
            if (value is int) {
                value++;
                value += 1;
                return value;
            }
            return 1;
        }
    """, obj="nullable-cast")
    compare(counter + """
        fn<int> step(Counter? c) {
            int n = 42;
            def result = c?.add(if (true) { n = 1; 2; } else 0) ?: n;
            return result;
        }
        fn<int> main() = if (step(null) == 42) step({40}) else 1;
    """, obj="nullable-guard")
    # The guard and the call must share one indexed receiver. Mutations
    # affect the cell, and a missing receiver skips argument evaluation.
    compare(counter + """
        fn<int> main() {
            Counter?[1] fixed = [{19}];
            Counter?[] dynamic = [{20}, null];
            int index = 0;
            fixed[0]?.add(1);
            dynamic[if (true) { index++; 0; } else 1]?.add(1);
            dynamic[index]?.add(if (true) { index++; 1; } else 0);
            if (index != 1) return 1;
            if (fixed[0] != null) fixed[0].add(1);
            return (fixed[0]?.n ?: 0) + (dynamic[0]?.n ?: 0);
        }
    """, obj="nullable-receiver")
    compare(counter + """
        fn<int> main() {
            Counter?[] a = [{40}, null];
            return a[0]?.add(if (true) { a[1] = null; a.insert(1, null); 42 - a[0].n; } else 1) ?: 0;
        }
    """)
    compare("""
        fn<int[]?> make(bool full) = if (full) [40, 2] else null;
        fn<int> read(int[]? a) {
            int[]? b = a;
            a?.clear();
            if (b == null) return 0;
            b[0] += b.removeAt(1);
            return b[0];
        }
        fn<int> main() = if (read(make(false)) == 0) read(make(true)) else 1;
    """, obj="nullable-copy")
    compare("""
        typedef<struct> Cell { pub int? n; }
        fn<bool> same(final Cell? x, final Cell? y) = x == y;
        fn<int> main() {
            if (!same(null, null) || same(null, {null})) return 1;
            if (!same({null}, {null}) || same({0}, {null})) return 2;
            return if (same({0}, {0})) 42 else 3;
        }
    """, obj="nullable-equality")
    compare("""
        fn<bool> same(final int[]? a, final int[1]? b) = a == b;
        fn<int> main() = if (same([42], [42]) && same(null, null) && !same([], null)) 42 else 1;
    """, obj="nullable-arrays")
    # A field remembers a known zero width across null and a copy.
    # A fresh containing struct replaces the entire shape history.
    history = """
        typedef<struct> Grid { pub int[][]? rows; }
        fn<int> resize(bool reset) {
            Grid grid = {[[]]};
            grid.rows = null;
            Grid copy = grid;
            if (reset) copy = {null};
            copy.rows = [[42]];
            if (copy.rows == null) return 0;
            return copy.rows[0][0];
        }
    """
    compare(history + "fn<int> main() = resize(false);", obj="remember-width")
    compare(history + "fn<int> main() = resize(true);", obj="replace-width")
    compare("""
        typedef<struct> Grid { pub int[][]? rows; }
        fn<int> main() {
            Grid a = {[]};
            a.rows?.append([40,2]);
            Grid b = a;
            if (a != b || a.rows == null) return 1;
            a.rows[0] = [1,2];
            if (a == b) return 2;
            a.rows.clear();
            a.rows = null;
            if (b.rows == null) return 3;
            return b.rows[0][0] + b.rows[0][1];
        }
    """, obj="copy-grid")
    compare("""
        typedef<struct> Grid {
            pub int[][]? rows;
            pub mt push() { rows?.append([40, 2]); }
        }
        fn<int> read(Grid grid) {
            if (grid.rows == null) { grid.rows = [[0, 0]]; }
            return grid.rows[0][0] + grid.rows[0][1];
        }
        fn<int> main() {
            Grid g = {null};
            g.push();
            if (read(g) != 0) return 1;
            g.rows = [];
            g.push();
            return read(g);
        }
    """, obj="guarded-grid")
    compare("""
        typedef<struct> Row { pub int[2]? fixed, pub int[]? items; }
        fn<Row> edit(Row r) { r.fixed = null; r.items?.append(1); return r; }
        fn<int> main() {
            Row a = {[40, 2], [42]};
            Row b = edit(a);
            if (a.fixed == null || a.items == null || a.items::size != 1) return 1;
            if (b.fixed != null || b.items == null || b.items::size != 2) return 2;
            return if (b.items[0] == 42) a.fixed[0] + a.fixed[1] else 3;
        }
    """, obj="mixed-fields")
    compare("""
        typedef<struct> Row { pub int[]? cells; }
        typedef<struct> Box { pub Row[1] items; }
        fn<int> main() {
            Row[1] rows = [{[42]}];
            Box saved = {rows};
            Box copy = saved;
            rows[0].cells = null;
            saved.items[0].cells = null;
            if (copy.items[0].cells == null) return 1;
            return copy.items[0].cells[0];
        }
    """, obj="copy-row-cells")
    # The RHS removes the outer cell before the fixed field can be updated.
    compare("""
        typedef<struct> Row { pub int[2] pair; }
        fn<int> main() {
            Row[] rows = [{[1, 2]}];
            rows[0].pair[0] = (if (true) { rows.clear(); 9; } else 0);
            return 1;
        }
    """, obj="managed-bounds")
    # A method borrows the original cell, including its enclosing buffers.
    compare("""
        typedef<struct> Row {
            pub int[2] pair, pub int[] cells;
            pub mt<int> add(int n) { pair[0] += n; cells.append(pair[0]); return pair[0]; }
        }
        fn<int> main() {
            Row[][] grid = [[{[40, 0], []}]];
            return grid[0][0].add(if (true) { grid.clear(); 2; } else 0);
        }
    """, obj="managed-receiver")
    compare("""
        fn<int> main() {
            int[][] unset = [];
            int[][] known = [[]];
            known.clear();
            if (known == unset) return 1;
            return if (known == []) 42 else 2;
        }
    """, obj="empty-width")
    compare("""
        typedef<struct> A { pub int? n; }
        typedef<struct> B { pub A? a; }
        fn<int> read(final B? b) = b?.a?.n ?: 7;
        fn<int> main() = read({{42}});
    """)
    compare("""
        fn<bool> same(final Range<float>? a, final Range<float>? b) = a == b;
        fn<int> main() = if (same(null, null) && !same(null, 1.0..2.0)) 42 else 1;
    """)
    compare("""
        fn<int> test(final int[]? a) {
            int[1]? b = a;
            if (b == null) return 42;
            return b[0];
        }
        fn<int> main() = test(null);
    """)
    compare("fn<int> main() { int[] a = [42]; return a[if (true) { a = [1]; 0; } else 1]; }")
    compare("fn<int> main() { int[] a = []; int[0] b = []; return if (a == b) 42 else 0; }")
    # The index and old value must be evaluated once, before the RHS can
    # reallocate the backing storage or remove the selected element.
    compare("""
        fn<int> main() {
            int[] a = [40];
            int hits = 0;
            a[if (true) { hits++; 0; } else 0] += if (true) { a.reserve(80); a[0] = 1; 2; } else 3;
            return if (hits == 1) a[0] else 0;
        }
    """, obj="reallocate")
    compare("fn<int> main() { int[] a = [40]; a[0] += if (true) { a.clear(); 2; } else 3; return 0; }",
            obj="recheck")
    compare("fn<int> main() { int[2] a = [1,2]; unsigned int<97> i = 18446744073709551616; return a[i]; }",
            obj="wide-index")
    compare("fn<int> main() = f([1,2]); fn<int> f(int[] a) { int[3] b = a; return b[0]; }", obj="length")
    compare("""
        fn<int> main() = f(true);
        fn<int> f(bool more) { int[] a = [1]; if (more) a = [1,42]; int[2] b = a; return b[1]; }
    """)
    compare("""
        fn<int> main() = f(0.0);
        fn<int> f(float n) { def r = 0.0..3.0; r.end = 1.0 / n; for (def x <- r) return 42; return 0; }
    """, obj="endpoint")

    # The native object is linked and executed by the lit fixture.
    compare("pub fn<int> main() = sum(6); fn<int> sum(int n) = if (n == 0) 21 else n + sum(n - 1);")
    for kind, suffix in (("assembly", "s"), ("object", "o")):
        reference = root / f"native.{suffix}"
        succeed(compiler, "--kind", "executable", "--src", source, "--emit", kind, "-o", reference)
        args = ("--emit-object", root / "sum.o") if kind == "object" else ("--emit", kind)
        succeed(bootstrap, "--target", triple, source, *args)
        actual = root / "sum.o" if kind == "object" else source.with_suffix(".s")
        assert reference.read_bytes() == actual.read_bytes(), kind


if __name__ == "__main__":
    main()
