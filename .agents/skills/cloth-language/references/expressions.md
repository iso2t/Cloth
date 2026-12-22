<!-- SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception -->

# Expressions

## Literals and interpolation

~~~cloth
fn<string> describe(int? count) {
    def value := count ?: 0;
    int[3] sizes = [0b10, 0o10, 0x10];
    char mark := 'λ';
    def raw := """{literal}""";
    return #"{{{value}}} {sizes[0]} {mark} {raw}";
}
~~~

- Use decimal digits or `0b`, `0o`, and `0x` integer prefixes. Underscores separate digits. Decimal literals accept an integer suffix (`12i`) or a float suffix (`12f`, `1.25F`). The sign is a unary operator. [Numeric scanner](../../../../Compiler/Frontend/src/lexer/lexer.co) · [Literal decoding](../../../../Compiler/Frontend/src/token/numeric_literals.co)
- A character literal holds one Unicode scalar or escape. Double quotes delimit ordinary strings. Triple double quotes preserve the raw contents, including newlines. In `#"..."` an expression goes inside `{...}`, and doubled braces spell literal braces in the text. Ordinary strings and character literals accept escapes such as `\n` and `\\`. [Lexer](../../../../Compiler/Frontend/src/lexer/lexer.co) · [Interpolation parser](../../../../Compiler/Frontend/src/parser/subs/expression_parser.co)
- Square brackets delimit an array literal. A bracket after an expression indexes it. Braces in expression position hold comma-separated struct field values. A brace initializer directly after a binding operator has extra disambiguation rules. [Primary and postfix expressions](../../../../Compiler/Frontend/src/parser/subs/expression_parser.co) · [Binding forms](statements.md)

## Calls, access, and casts

~~~cloth
typedef<class> Box(pub int value) {
    pub mt<int> read() = value;
}

fn<T> first<T>(T value) = value;

fn inspect(Box? box) {
    def value := box?.read() ?: 0;
    def copy := first<int>(value);
    def widened := copy -> float;
    def sameType := widened is float;
    def width := int::size;
    def other := Box::new(value);
}
~~~

A dot selects a field or method. `?.` starts a guarded member chain. With `::`, an identifier alone produces a provider access and an identifier with arguments produces a state call. Scoped `::new` produces a `NewExpression`. The owner releases the instance automatically when its lifetime ends. The parser records provider and method names for later resolution. [Postfix forms](../../../../Compiler/Frontend/src/parser/subs/expression_parser.co) · [Provider nodes](../../../../Compiler/Frontend/src/ast/source_unit.co)

`value -> Type` parses as a cast. An identifier with parentheses after the arrow, as in `self -> On()`, parses as a state transition with an optional payload expression. `is` has dedicated type-check and expression-target parsing. [Arrow and type-check parsing](../../../../Compiler/Frontend/src/parser/subs/expression_parser.co)

## Operator grouping

Among ordinary binary operators, precedence rises from `?:` through `||`, `&&`, equality (`==`, `!=`, `===`), comparisons, addition and subtraction, multiplication, division and remainder, then `**`. The parser gives `..` and `..=` precedence between comparisons and addition, with `->` between ranges and addition. `?:` and `**` group to the right. Power binds inside a leading sign, so `-2 ** 2` groups as `-(2 ** 2)`. Use parentheses to express a different grouping. [Precedence table and infix parser](../../../../Compiler/Frontend/src/parser/subs/expression_parser.co) · [Cast and power precedence](../../../../Compiler/Frontend/src/parser/subs/expression_parser.co)
