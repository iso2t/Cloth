# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Check the Cloth parser's tree shapes and compare errors with the native driver."""

import subprocess
import sys
from pathlib import Path


def run(program, *args):
    return subprocess.run([program, *args], capture_output=True, timeout=15)


def main():
    compiler, bootstrap, directory, root, *target_args = sys.argv[1:]
    path = Path(directory) / "parse 計算.clib"

    def tree(text):
        path.write_bytes(text.encode())
        result = run(bootstrap, "-P", "--src", path)
        assert result.returncode == 0 and not result.stderr, (text, result.stderr)
        return result.stdout.decode().splitlines()

    result = run(bootstrap, "-P", Path(root) / "Frontend/src/lexer/lexer.co")
    assert result.returncode == 0 and not result.stderr, result.stderr
    assert result.stdout.startswith(b"SourceUnit [")
    assert b"ClassDeclaration: Lexer " in result.stdout
    assert b"MethodDeclaration: scan " in result.stdout

    assert tree("") == ["SourceUnit [1:1-1:1]"]
    assert tree("// comment\r\n") == ["SourceUnit [2:1-2:1]"]
    assert tree("fn<bool> lineBreak(char ch) = ch == '\\n' || ch == '\\r';\n") == """\
SourceUnit [1:1-2:1]
  FunctionDeclaration: lineBreak [1:1-1:55]
    ReturnType: bool [1:4-1:8]
    Parameter: ch [1:20-1:27]
      TypeReference: char [1:20-1:24]
    ExpressionBody [1:29-1:55]
      BinaryExpression: || [1:31-1:55]
        BinaryExpression: == [1:31-1:41]
          NameExpression: ch [1:31-1:33]
          CharacterLiteral: 10 [1:37-1:41]
        BinaryExpression: == [1:45-1:55]
          NameExpression: ch [1:45-1:47]
          CharacterLiteral: 13 [1:51-1:55]""".splitlines()

    pointer = tree("fn<int> read(int** p) = **p;")
    assert pointer[-3:] == [
        "      UnaryExpression: * [1:25-1:28]",
        "        UnaryExpression: * [1:26-1:28]",
        "          NameExpression: p [1:27-1:28]",
    ]

    def shape(text):
        return "\n".join(line.rsplit(" [", 1)[0] for line in tree(text))

    powers = shape("fn<int> f() = -2 ** 3 ** 4 + 5 * 6;")
    assert powers.endswith("""\
      BinaryExpression: +
        UnaryExpression: -
          BinaryExpression: **
            IntegerLiteral: 2
            BinaryExpression: **
              IntegerLiteral: 3
              IntegerLiteral: 4
        BinaryExpression: *
          IntegerLiteral: 5
          IntegerLiteral: 6"""), powers

    calls = shape("""\
fn<int> half(int x) = f<Box<int>>(x)>>1;
fn choose() { def x := pair(if (ok) 4 else 2, 3); x >>= 2; }
fn<bool> test() = n is low + 1..=high << 1 && ready;
""")
    assert "BinaryExpression: >>\n        CallExpression: f\n          TypeArgument: Box<int>" in calls
    assert "IntegerLiteral: 2\n          IntegerLiteral: 3\n      Assignment: >>=" in calls
    assert "BinaryExpression: &&\n        BinaryExpression: is" in calls
    assert "BinaryExpression: ..=\n            BinaryExpression: +" in calls

    checks = shape("""\
fn<bool> a() = n is low<int>()..high;
fn<bool> b() = x is T? -> bool;
fn<bool> c() = y is T[] -> bool;
fn log() = print(1);
""")
    assert "BinaryExpression: ..\n          CallExpression: low" in checks
    assert checks.count("CastExpression: ->\n        TypeCheck: is") == 2
    assert checks.endswith("ExpressionBody\n      CallExpression: print\n        IntegerLiteral: 1")

    guards = shape("""\
fn f() {
    int n |0..bounds
        .high| = 1;
    int m |LIMITS| := 2;
    int mask |0..=(1 | 2)| = a | b;
    def a := source -> pkg.Amount;
    def b := if (ok) { obj
        .field = 7; obj.field; } else { 0; };
    Box<Item> box := {1, 2};
    int later = { return 7; };
    (*ptr) = 2;
    for (def i <- 0..=3; i++) if (i == 1) continue; else break;
    for (def n <- items) |n != null| consume(n);
    while (next()) |ready| {}
    do |ready| break; while (again);
    while (ready) { continue |skip|; break |done|; }
    obj -> Active(n) |ready|;
    obj::Active::tick() |obj is Active|;
    obj <- Active |done|;
    a, b = b, a |swap|;
    mask |= bits |ready|;
    items[i]++ |valid|;
    return x, y |ok|;
}""")
    assert guards.count("BindingGuard") == 3
    assert guards.count("LoopGuard") == 3
    assert guards.count("JumpGuard") == 3
    assert guards.count("StateGuard") == 3
    assert guards.count("AssignmentGuard") == 3
    assert guards.count("BinaryExpression: |") == 2
    entry = shape("""\
fn<int> get(int? n) |n != null| = n;
typedef<interface> I { pub mt f(int n) |n > 0|; }
typedef<class> C { pub state<int> ::get(int n) |n > 0|; }
""")
    assert entry.count("CallableGuard") == 3
    lists = shape("""\
fn<int> get(int? n)|n != null,n > 0|=n;
typedef<struct> S |a >= 0, a < b| { pub int a, pub int b; }
fn f(bool a, bool b) { return |a || b, test(a, b)|; }
""")
    for kind in ("CallableGuard", "TypeGuard", "JumpGuard", "BinaryExpression: &&", "BinaryExpression: ||"):
        assert lists.count(kind) == 1, (kind, lists)
    compact = shape("""\
fn<int> get(int n)| n > 0 |=n;
typedef<struct> Bounds|low <= high|{ pub int low, pub int high; }
fn f(int flags, bool ok) {
    int n| 0..4 |=2;
    while(ok)| ok |n++| ok |;
    flags|=1|2|ok|;
    flags... { when 1|2| ok |= {}; when _ = {}; }
    return |ok |;
}
""")
    for kind in ("CallableGuard", "TypeGuard", "BindingGuard", "LoopGuard", "JumpGuard", "Assignment: |="):
        assert kind in compact, (kind, compact)
    assert compact.count("AssignmentGuard") == 2
    assert compact.count("BinaryExpression: |") == 2
    types = shape("""\
typedef<struct> Pair<T> |low <= high| { pub T low, pub T high; }
typedef<class> Base(pub int mask) |(mask | 2) == 3|;
typedef<class> Derived(int n) : Base(n) |n > 0| {}
""")
    assert types.count("TypeGuard") == 3
    assert "BinaryExpression: |" in types
    for name in ("MemberExpression: high", "TypeReference: pkg.Amount", "Assignment: =",
                 "StructLiteral", "DeferredBlock", "ForStatement", "Update: ++", "ContinueStatement"):
        assert name in guards, (name, guards)

    declarations = shape("""\
using missing.module: Thing;
pub using lib: *;
interop<C> { /* preamble */ }
interop<ASM> { .text }
fn increment(int n) { interop<ASM, x86_64>(eax <-> n) { inc eax } }
pub { namespace test {
    typedef<interface> Contract { pub mt<int> read() = default (1); }
    typedef<enum> Flag(pub int code) { pub Off(0), pub On(1); }
    final typedef<class> Machine(pub def<int> n) : Contract {
        default state<void> Idle;
        state<int> ::value();
        pub mt<int> read() = n;
        pub fn<int> zero() = 0;
    }
    typedef<state<int>> Active for Machine { mt<int> value() = state; }
} }
""")
    for name in ("ImportDeclaration: missing.module", "ImportSelection: *", "InteropPreamble: C",
                 "InteropPreamble: ASM", "InteropStatement: ASM", "RegisterBinding: <->", "PublicBlock",
                 "NamespaceDeclaration: test", "InterfaceDeclaration: Contract", "EnumCase: On",
                 "ClassDeclaration: Machine", "StatePrototype: value", "StateExpression: state"):
        assert name in declarations, name

    literals = shape('fn f() { print(#"a{{{1}}}" "next", 0x1_0000000000000000, ４.２E+𝟘_𝟙F); }')
    for name in ('StringSegment: "a{"', 'StringSegment: "}next"', "IntegerLiteral: 18446744073709551616",
                 "FloatLiteral: 4.2E+01"):
        assert name in literals, name

    def nested(depth):
        return "fn<" + "Box<" * depth + "int" + ">" * depth + "> make() = value;"

    assert shape(nested(256)).count("TypeArgument: ") == 256
    for text in (
        "using m:\r\n é, e\u0301;", "using a: x, ;", "fn f() {} using a: x;", "mt m() {}",
        "typedef<interface> I { fn f() {} }", "typedef<enum> Bad {}", "fn f() { x := 2; }",
        "fn f() { def x := { make<A, B>() }; }", "fn f() { a?.b.c = 0; }",
        "fn f() { a.b::c = 0; }", "fn f() { for (i <- xs) {} }", "fn f() { while (ready); }",
        "fn f() { do || {} while (ready); }", "fn f() { while (ready) |ok| |more| {} }",
        "fn f() { return |ready; }", "fn f() { break |ready| |done|; }",
        "fn f() { obj::tick() ||; }", "fn f() { obj -> Ready |ok| |more|; }",
        "fn f() { x++ |ok; }", "fn f() { a, b = b, a |ok| |more|; }",
        "fn f() { a += b += 1; }", "fn f() { a, b +=, -= 1, 2; }", "fn f() { a, b := 1, 2; }",
        "fn f() { def x = a++; }", "fn f() { consume(a++); }", "fn f() { a++, b--; }",
        "fn f() { for (int i <- 0..4; i, j++) {} }", "fn f() { for (int i <- 0..4; i, j += 1) {} }",
        "fn f() || {}", "fn f() |ok| |more| {}", "fn f() |true = work();",
        "fn f() { int n { .constraint = 0..4 } = 0; }", "fn f() { int n |0..4 = 0; }",
        "fn f() { int n | | = 0; }", "fn f() { x > > y; }", "fn f() { foo(1,); }",
        'fn f() { string é = "x"\r\n}', "fn f() { int n = 0; ", "fn f() { int n = 0; 🐈 }",
        "fn ok() {}\nfn<int> bad() = ;", nested(257), "fn<int> huge() = 0x1" + "0" * 16384 + ";",
    ):
        path.write_bytes(text.encode())
        expected = run(compiler, *target_args, "--src", path)
        actual = run(bootstrap, "-P", path)
        assert expected.returncode == actual.returncode == 1, text
        assert not actual.stdout and actual.stderr == expected.stderr, (text, expected.stderr, actual.stderr)


if __name__ == "__main__":
    main()
