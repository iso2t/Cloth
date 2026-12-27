<!-- SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception -->

# Statements and control flow

## Bindings, assignments, and results

~~~cloth
typedef<struct> Point { pub int x, pub int y; }

fn<int, int> limits() = 1, 4;

fn update() {
    int low, high = limits();
    _, high = limits();
    Point point = {low, high};
    int[2] pair = [point.x, point.y];
    pair[1], point.x *= 2;
    int later := { return high; };
}
~~~

`=` declares mutable bindings and `:=` declares immutable ones. The choice applies to the whole declaration. Each explicit type covers the following names until a new type or `def` appears. In `int x, ?y, def label, ready = 1, null, "go", true;`, only `y` adds outer nullability. The last two names infer independently. An eager local can infer a known nullable type, but bare `null` needs an annotation. [Binding parser](../../../../Compiler/Frontend/src/parser/subs/bindings_parser.co) · [Receiving several results](../../../../Documentation/language/statements/Bindings.rst#receiving-several-results)

A group accepts one shared scalar, one scalar per position or one producer with the matching result count. Use `_` to discard a position. With several destinations, `=` captures the results before selecting the destinations. For compound updates, Cloth captures all destinations and their original values before evaluating operands. Use one operator per statement, such as `x, y += dx, dy;`, `x, y **= 2;` or `x, y++;`. Postfix updates require writable targets throughout. A trailing guard applies to the whole group. [Grouped updates](../../../../Documentation/language/statements/Bindings.rst#grouped-updates)

`&&=`, `||=` and `?:=` update true, false and absent destinations respectively. A skipped position skips its operand and store. A shared producer runs once if any destination needs it. [Conditional assignment](../../../../Documentation/language/statements/Bindings.rst#conditional-assignment)

A binding initializer has two brace forms. In the example, `{low, high}` constructs a struct literal and `{ return high; }` supplies a deferred block. [Statement parser](../../../../Compiler/Frontend/src/parser/subs/statement_parser.co)

## Conditions and loops

~~~cloth
fn<int> total(int[] values) {
    def sum = 0;
    for (def value <- values) sum += value;
    for (int i <- 0..=2; i++) {
        continue |i == 1|;
        sum += i;
    }
    while (sum < 3) { sum++; }
    do { sum--; } while (sum > 9);
    return if (sum < 0) { 0; } else { sum; };
}
~~~

- `if (condition)` accepts a block or a single statement, followed by optional `else if` branches and an optional `else`. It is also a primary expression, as in the return above. [Conditional parser](../../../../Compiler/Frontend/src/parser/subs/statement_parser.co) · [Expression parser](../../../../Compiler/Frontend/src/parser/subs/expression_parser.co)
- A [jump guard](../../../../Documentation/language/statements/ControlFlow.rst#jump-guards) runs before the jump. Here `continue |i == 1|;` skips the addition for 1 and still runs `i++`. A [loop guard](../../../../Documentation/language/statements/ControlFlow.rst#loop-guards) can filter the whole body, as in `for (int i <- 0..=2; i++) |i != 1| sum += i;`.
- A `for` header binds an inferred `def name` or an explicit `Type name`, followed by `<-`. An outer `..` or `..=` introduces a range. A range may add `;` followed by an update targeting the same binding. An element loop ends its header after the source expression. [For parser](../../../../Compiler/Frontend/src/parser/subs/loops.co)
- `while` takes a parenthesized condition before its body. `do` takes its body first and ends with `while (condition);`. Both forms accept braced or single-statement bodies. `break` and `continue` produce jump statements. [While](../../../../Compiler/Frontend/src/parser/subs/loops.co) · [Do-while](../../../../Compiler/Frontend/src/parser/subs/loops.co) · [Shared loop bodies](../../../../Compiler/Frontend/src/parser/subs/loops.co)
- End each simple statement with `;`, including the last one before `}`. Braced controls end at their closing brace. A braced conditional value arm ends its result list with `;`, and the enclosing binding or return takes its own terminator. [Statement grammar](../../../../Compiler/Frontend/src/parser/parser.co) · [Struct grammar](../../../../Compiler/Frontend/src/parser/subs/declaration_parser.co)

## Match expressions and statements

~~~cloth
fn<string> itemCount(int? count) = count... {
    when null = "unknown";
    when 0 = "no items";
    when 1 = "one item";
    when _ = #"{count} items";
};
~~~

Cloth evaluates the subject once and selects the first arm whose pattern and guard pass. The `null` arm handles absence, so the final `when _` can read `count` as an integer. Every match must be exhaustive, including a statement match. Guarded arms do not establish coverage. See [match expressions and statements](../../../../Documentation/language/statements/ControlFlow.rst#match-expressions-and-statements).
