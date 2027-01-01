# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
"""Inputs and expected results for the language reference, in page order."""


def values(suite):
    checks = {
        "arrays/FixedSize": ["last() == 12", "example() == 7", "calls() == 3"],
        "arrays/Growable": ["takeRow([])[0] == 1 && takeRow([])[1] == 2 && takeRow([[7, 9]])[0] == 7"],
        "bindings/Assignment": ["countDown(10) == 7"],
        "bindings/Constants": [
            'VERSION == "1.0.0" && Packet.HEADER_BYTES == 8',
            "HAS_SIZE_TYPE && WORD_BITS == usize::size * 8",
            "READY && VALUE == 42",
            "HAS_LAST && CLOSED.end == 15",
        ],
        "bindings/DeferredBindings": ["reads() == 3"],
        "control-flow/Patterns": [
            "sign(null) == -2 && sign(-1) == -1 && sign(8) == 8 && sign(10) == 10",
            'permissions(3, true) == "Read and write" && permissions(3, false) == "RW"',
        ],
        "declarations/Interfaces": ["measure(Gauge::new(21)) == 42"],
        "declarations/Variants": [
            'describe(Token.Integer(42)) == "number 42" && describe(.End) == "end"',
            "example() == 1290 && horizontal(.Quit) == 0",
            'message(.Right("Hello")) == "Hello" && message(Either<int, string>.Left(3)) == "error 3"',
            'label(.Ok(.Integer(0))) == "zero" && label(.Ok(.Integer(-1))) == "negative" '
            '&& label(.Ok(.Integer(42))) == "number 42" && label(.Ok(.End)) == "done" '
            '&& label(.Error("bad")) == "bad"',
            "initial()",
            "total() == 42 && Distance.Unknown.amount() == 0",
        ],
        "expressions/Defaults": ["clear() == 0", "read() == 0"],
        "expressions/Interpolation": ['greeting("Ada", "Thursday") == "Hello Ada! It is Thursday."'],
        "expressions/MemberAccess": ['find(null) == null && !hasNeedle(null) && hasNeedle("needle")'],
        "expressions/TypeInformation": [
            "rows() == 2 && columns() == 3 && unsignedByte()",
            "last([1, 2, 3]) == 3",
        ],
        "generics/Bounds": ["same(2, 2)", "unsignedRight<unsigned int<8>>(8, 1) == 4",
                            "addHalf<float>(1.0) == 1.5"],
        "generics/TypeParameters": ["narrow(21) == 42 && twice<unsigned int<8>>(150) == 44"],
        "guards/index": ["first([7], true, false) == 7"],
        "guards/Jumps": ["divide(null) == 0 && divide(0) == 0 && divide(2) == 42",
                         "sumUntilNegative([null, 1, 2, -1, 3]) == 3"],
        "guards/Loops": ["sumPositive([null, -1, 0, 2]) == 2", "sumEven() == 6 && sumOdd() == 9"],
        "guards/Preconditions": ["divide(84, 2) == 42 && unwrap(7) == 7 && read([8], 0) == 8",
                                 "Meter::new().read(3) == 3"],
        "lexical/Comments": ["minutes(2) == 120"],
        "lexical/SourceFiles": ['label(3) == "count = 3"'],
        "names/Visibility": ["answer(Counter::new(41)) == 42"],
        "objects/DataProviders": ["WIDTH == 4 && last([0, 1, 2, 3]) == 3"],
        "objects/Dispatch": ["measure(Gauge::new()) == 42"],
        "objects/Fields": ["width(Size::new(7, 9)) == 7"],
        "objects/Inheritance": ["Derived::new().read() == 2 && Derived::new().read(5) == 6"],
        "objects/Methods": ["example()"],
        "operators/BitSlices": ["flags(0x0AB00000) == 0xAB", "EXPONENT == 128",
                                "withFlags(0, 7) == 0x00700000 && clearSign(-1.0) == 1.0"],
        "operators/Bitwise": ["toggle(0x800, 3) == 0x808"],
        "operators/Comparison": ['needsParser(true, Mode.Tree) && invalid("x") && qualifies(3, 1, 2)'],
        "operators/Membership": ["within(1) && !within(4)"],
        "ownership/ReturnValues": ["choose(false, Item::new(1)).value == 42"],
        "states/index": ["load(Meter::new()) == 42"],
        "types/Booleans": ["inBounds(2, 3) && !inBounds(-1, 3) && !inBounds(3, 3)"],
        "types/FloatingPoint": ["add14(1.0, 0.5) == 1.5 && unitStep(0.0) == 1.0",
                                "CUSTOM_SIGN == 1 && CUSTOM_FRACTION == 128"],
        "types/Strings": ['greeting("Ada") == "Hello, Ada!"'],
    }
    for page, checks_for_page in checks.items():
        for source, condition in zip(suite.page("language/" + page), checks_for_page, strict=True):
            suite.test(source, check=condition)


def programs(suite):
    for page, statuses in {
        "arrays/Borrowing": [42, 42, 42, 42, 42],
        "arrays/Copying": [42, 42],
        "bindings/ConditionalAssignment": [41],
        "declarations/Classes": [1, 42],
        "declarations/Structs": [7],
        "types/FunctionTypes": [12],
        "types/Nullable": [42],
        "types/References": [16, 42, 3, 42, 0, 42, 12, 12],
    }.items():
        for source, status in zip(suite.page("language/" + page), statuses, strict=True):
            suite.test(source, status=status)

    for page, outputs in {
        "AggregateOwnership": ["10 3 17 7", "3 12 2", "101 10 101 2 1 20", "17 7"],
        "Destruction": ["42 142 0"],
        "Lifetimes": ["1 105 3 2 4"],
        "Moving": ["17 107 7 42", "11 1 12 2"],
        "Owners": ["2 11 1"],
        "Parameters": ["17 7 27 42 142"],
    }.items():
        for source, lines in zip(suite.page("language/ownership/" + page), outputs, strict=True):
            suite.test(source, output=lines.replace(" ", "\n") + "\n")

    alias, = suite.page("language/ownership/Aliases")
    suite.test(alias, reject="C3092")
    pointers = suite.page("language/types/Pointers")
    for source, status in zip(pointers, [13, 42, 42, None, 9, None, 42, 42, 42], strict=True):
        if status is not None:
            suite.test(source, status=status)
        elif "readOrZero" in source:
            suite.test(source, check="readOrZero(null) == 0")
        else:
            suite.test(source, reject="C3147")


def statements(suite):
    def page(name):
        return suite.page("language/" + name)

    def inside(body, condition, prefix=""):
        suite.test(prefix + "\npub fn<int> main() {\n" + body +
                   "\nreturn if (" + condition + ") 0 else 1;\n}")

    local, grouped, moved = page("bindings/Variables")
    suite.test(local, status=42)
    suite.test(grouped, check="span() == 3")
    suite.test(moved, check="moved() == 42")
    swap, update = page("bindings/MultipleAssignment")
    suite.test(swap, status=42)
    suite.test(update, check="example() == 72")

    condition, choose = page("control-flow/Conditionals")
    suite.test(condition, check="choose(true) == 42 && choose(false) == 7")
    inside("int a, int b = choosePair(true);", "a == 4 && b == 3", choose)
    integer, floating = page("control-flow/For")
    inside(integer, "total == 42")
    inside(floating, "visits == 5")
    loop, = page("control-flow/While")
    inside(loop, "count == 1")
    digits, present = page("control-flow/Iteration")
    inside(digits, "result == 42")
    inside("def list = std::List<int?>::new; list.append(3); list.append(null);",
           "sumPresent(list) == 3", present)
    describe, receive, pair, total = page("control-flow/Match")
    suite.test(describe, check='describeMode(Mode.Help, true) == "Detailed help"')
    suite.test(receive, check="read() == 42")
    inside("int low, int high = pair(false);", "low == 10 && high == 100", pair)
    suite.test(total, check="sum() == 6")

    mode, theme, constants, token = page("declarations/Enums")
    suite.test(mode, status=42)
    suite.test(mode.split("pub fn<int> main")[0] + constants,
               check='COUNT == 2 && TAG == 1 && CODE == 42 && LABEL == "On"')
    suite.test(theme, check="Theme.Light.accent == Color.Blue && Theme.Dark.accent == Color.Red")
    suite.test(token, check='tokenName(TokenType.EndOfFile) == "EOF"')
    pair, choose = page("generics/TypeArguments")
    inside("Pair<int, bool> p = {42, true};", "p.left == 42 && p.right", pair)
    suite.test(choose, check="chooseByte(42) == 42")
    keys, = page("operators/Equality")
    inside("Point a = {7, 1}; Point b = {7, 2}; UserKey c = {7, 1}; UserKey d = {7, 2};",
           "a != b && c == d", keys)
    position, scale = page("operators/Overloading")
    inside("Position a = {2}; Position b = {5};", "a + 3 == b", position)
    inside("float<16> half = 40.0; float<64> wide = 40.0;",
           "(Scale.One + half)::type::width == 32 && (Scale.Two + wide)::type::width == 64", scale)

    health, update = page("guards/Assignments")
    suite.test(health, check="setHealth(null) == 40 && setHealth(42) == 42 && spread(7, 2) == 5")
    helpers = """
        fn<int> index(int& trace, int n) { trace = trace * 10 + n; return 0; }
        fn<unsigned int<4>> produce(int& trace, int n) { trace = trace * 10 + n; return 3; }
    """
    for flag, expected in [("true", "trace == 12 && words[0] == 3"), ("false", "trace == 0")]:
        inside("int[1] words = [0]; int trace = 0; bool enabled = " + flag + ";\n" + update,
               expected, helpers)
    retries, setter, accepts = page("guards/Constraints")
    suite.test(retries, check="setRetries(3) == 3")
    suite.test(setter, status=2)
    suite.test(accepts, check="acceptsThree()")
    bounds, savings = page("guards/Invariants")
    suite.test(bounds, status=42)
    suite.test(savings, check="Savings::new(10).balance == 10")
    accumulator, = page("guards/States")
    inside("def a = Accumulator::new(); update(a, 3, true);", "a.total == 3", accumulator)
    transitions, = page("states/Transitions")
    inside("def player = Player::new();\n" + transitions, "player is Playing && !(player is Muted)",
           "typedef<class> Player { pub state<int> Playing; pub state<int?> Muted; }")

    hello, level, order, store, upper, keep, sample = page("expressions/Pipelines")
    suite.test(hello, stdin="Ada\n", output="What is your name?\nHello, Ada!\n")
    suite.test(hello, output="What is your name?\nHello, guest!\n")
    suite.test(level, check="level(5, true) == 0 && level(80, true) == 100 && level(80, false) == 140")
    suite.test(order, check="order() == 21")
    inside("int result = 0; Cache? cache = null; bool enabled = true;\n" + store, "result == 7", """
        typedef<class> Cache { pub mt<int> lookup(int n, int step) = n + step; }
        fn<int> options() = 1;
        fn<int> read() = 2;
        fn<int> fallback() = 7;
    """)
    suite.test(upper, check="upper() == 11")
    suite.test(keep, check="answer() == 42")
    suite.test(sample, check="SAMPLE == -5")


def imports(suite):
    math, bar, main, grid = suite.page("language/names/Namespaces")
    for filename, source in (("math/math.co", math), ("foo/bar.co", bar)):
        module = suite.work / filename
        module.parent.mkdir(exist_ok=True)
        module.write_text(source, encoding="utf-8")
    suite.test(main, output="4\n3\n")
    suite.test(grid, check="geometry::grid::advance(3) == 5")
    qualified, constants = suite.page("language/names/NameResolution")
    suite.test(qualified, output="4\n3\n")
    suite.test(constants, check="TAU > 6.28 && TAU < 6.29")
    selected, grouped, public = suite.page("language/names/Imports")
    suite.test(selected, check="program::twice(3) == 6 && program::add(3, 4) == 7")
    suite.test(grouped, check="std::root(9.0) == 3.0")
    (suite.work / "Arithmetic.co").write_text(public, encoding="utf-8")
    suite.test("using Arithmetic;", check="Arithmetic::add(1, 3) == 4")
    alias, rename, opened = suite.page("language/names/Aliases")
    suite.test(alias, output="routes/home\n")
    suite.test(rename, check='outputFile({"a"}, pathOf("routes")).spelling == "routes/a"')
    suite.test(opened, check='defaultDirectory().spelling == "routes"')


def interop(suite):
    (suite.work / "add.h").write_text("static inline int add_one(int n) { return n + 1; }\n")
    (suite.work / "meter.h").write_text("""
        #include <stddef.h>
        #define METER_READY 256
        static inline size_t meter_advance_count(size_t n, unsigned int step) { return n + step; }
        static inline const char *meter_label(void) { return "abc"; }
    """)
    add, ready = suite.page("language/interop/Declarations")
    suite.test(add, status=42)
    suite.test(ready, status=42)
    sample, count, floats = suite.page("language/interop/CallingC")
    suite.test("""interop<C> {
        #include <stdint.h>
        static uint16_t read_sample(int8_t n) { return n + 1; }
    }
    """ + sample, check="sample(2) == 3")
    suite.test(count, check="advance(1, 2) == 3 && labelEnd(2) == 5")
    suite.test(floats, check="nextSample(1.0, 2.0) > 1.0 && nextReading(1.0, 2.0) > 1.0")
    checksum, empty = suite.page("language/interop/Buffers")
    prototype, = suite.code("language/interop/Buffers", "c")
    (suite.work / "bytes.h").write_text("#include <stddef.h>\n" + prototype + "\n")
    suite.test(checksum, companion="Compiler/Tests/Frontend/Driver/Inputs/c-interop/bytes.c", status=42)
    suite.test("""interop<C> {
        #include <stddef.h>
        static unsigned int vendor_checksum(const unsigned char *p, size_t n) {
            return p && n == 0 ? 1 : 0;
        }
    }
    """ + empty, check="checksumNonNull([]) == 1")

    add, arm_add, twice = suite.page("language/interop/Assembly")
    arch = suite.target.split("-")[0]
    if arch in ("x86_64", "amd64") and "windows" not in suite.target:
        suite.test(add, status=42)
        suite.test(twice, status=42)
    if arch in ("aarch64", "arm64"):
        suite.test(arm_add, check="add(20, 22) == 42")
    else:
        suite.test(arm_add, reject="C3163")

    pause, multiply, swap = suite.page("language/interop/Registers")
    if arch in ("x86_64", "amd64"):
        suite.test(pause + "\npub fn main() { spinWait(); }")
        suite.test(multiply + """
            pub fn<int> main() {
                unsigned int<32> low, high = multiplyWide(0xFFFFFFFF, 2);
                return if (low == 0xFFFFFFFE && high == 1) 42 else 1;
            }
        """, status=42)
        suite.test(swap, check="byteSwap(0x12345678) == 0x78563412")
