<!-- SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception -->

# Types and members

## Type references and parameters

The primitive type spellings are `bool`, `char`, `string`, `int`, `float`, `void`, `typeinfo`, `usize`, and `isize`.
Numeric annotations include `unsigned int<8>` and `float<32>`. A named type can have a dotted path and a type argument
list. In a declaration, `?` marks the position immediately before it. For example, `int?[]` marks the element and
`int[]?` marks the array. `int[4][]` records two separate array
suffixes. [Type parser](../../../../Compiler/Frontend/src/parser/subs/type_parser.co) · [Type representation](../../../../Compiler/Frontend/src/ast/source_unit.co)

Type parameters follow a declaration name. A parameter can have bounds joined by `&`, a constructor bound such as
`new()`, or a default introduced with `=`. The parser also accepts `_` in a type argument list. Explicit call type
arguments require the name to touch `<` and the closing `>` to touch `(`, as in
`first<int>(value)`. [Parameters and call lookahead](../../../../Compiler/Frontend/src/parser/subs/type_parser.co) · [Type parameter nodes](../../../../Compiler/Frontend/src/ast/source_unit.co)

## Structs, enums, interfaces, and classes

~~~cloth
typedef<struct> Pair<T> {
    T left, T right;
    mt<T> first() = self.left;
}

typedef<enum> Mode(pub int code) { Off(0), On(1); }

typedef<interface> Sized {
    mt<int> length();
    mt<bool> empty() = default (self.length() == 0);
}

pub final typedef<class> Counter(pub int value) : Sized {
    Counter() : (0) {}
    pub mt<int> length() = self.value;
    operator +(int delta) -> int = self.value + delta;
    ~Counter {}
}
~~~

- In a struct, write comma-separated `Type name` fields. End a nonempty field list with one semicolon, including before `}`.
  An enum needs at least one case. Separate cases with commas and end the list with `;`.
  Its header declares read-only payload fields. Write `Type name` for a private field, `pub Type name` for a public field, or `pub { Type first, Type second }` for a public group. Use `= value` for a case default. [Struct parser](../../../../Compiler/Frontend/src/parser/subs/declaration_parser.co) · [Enum parser](../../../../Compiler/Frontend/src/parser/subs/declaration_parser.co)
- Use `mt` for a method. An interface accepts a signature ending in `;`, `= default (expression);`, or `= default { ... }`. A class or
  interface parent list starts with `:`. Class parents may also take constructor
  arguments. [Interface parser](../../../../Compiler/Frontend/src/parser/subs/declaration_parser.co) · [Method bodies](../../../../Compiler/Frontend/src/parser/subs/function_parser.co) · [Parent clauses](../../../../Compiler/Frontend/src/parser/subs/type_parser.co)
- Each class header parameter declares an instance field. `Type name` is final and private by default.
  Use `pub Type name` or `pub { Type first, Type second }` for public fields and `def<Type> name` for a mutable field. A class-body field uses
  `def<Type> name = expression;`. A secondary constructor repeats the class name and delegates with `: (arguments)`. The
  destructor is `~Name` followed directly by a block. A virtual class method uses `pub virtual mt`. An override uses `pub override mt`. [Class parser](../../../../Compiler/Frontend/src/parser/subs/declaration_parser.co)
- `operator` takes the operator spelling, parameters, an optional `->` result type, and a body. Nested type declarations
  use the same `typedef<kind>` header. Consult the enclosing member parser for valid positions and
  separators. [Operator declarations](../../../../Compiler/Frontend/src/parser/subs/function_parser.co) · [Nested type parsing](../../../../Compiler/Frontend/src/parser/parser.co)

## Class states

~~~cloth
typedef<class> Lamp {
    state<void> ::toggle();
    default state<void> Off {
        mt toggle() { self -> On(); }
    }
    state On;
}

pub typedef<state<void>> On for Lamp {
    mt toggle() { self -> Off(); }
}
~~~

Within a class, `state<void> ::toggle();` declares a state-method signature. `state<Type> Name { ... }` declares a nested
state, and `state Name;` attaches a separately declared state. An empty typed state can use `state<void> Name;`. Place `default` after any `pub` and before `state` to select the initial state.
Use `pub default(1) state<int> Busy {}` to supply an initial payload. A top-level state places its optional `pub` before `typedef` and names its host
with `for`. State bodies accept `init` blocks and `mt` methods. In a state method, `state` can appear as a payload
expression. [State grammar](../../../../Compiler/Frontend/src/parser/subs/declaration_parser.co) · [State nodes](../../../../Compiler/Frontend/src/ast/source_unit.co) · [State expressions](../../../../Compiler/Frontend/src/parser/subs/expression_parser.co)
