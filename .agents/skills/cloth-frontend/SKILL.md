---
name: cloth-frontend
description: Trace Cloth source through the lexer, parser, symbol table, and frontend semantic checker.
---

# Cloth frontend

<!-- SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception -->

Follow the [driver](../../../Compiler/Frontend/src/main.co) from source loading to the requested inspection mode or output. For the build commands, see the [repository guide](../cloth-repository/SKILL.md).

## Tokens and source locations

The [file loader](../../../Compiler/Frontend/src/file/source_file.co) validates the input. The [lexer](../../../Compiler/Frontend/src/lexer/lexer.co) uses the [token definitions](../../../Compiler/Frontend/src/token/token.co) and [numeric literal helpers](../../../Compiler/Frontend/src/token/numeric_literals.co). Source positions use one-based UTF-8 byte columns with an exclusive end. Keep original spans for diagnostics and normalized identifiers for lookup.

## Parsing and checking

- Use `-L --src PATH` to inspect tokens, `-P` for the tree and `-S` for symbols. The [parser](../../../Compiler/Frontend/src/parser/parser.co) adds nodes to a [source unit](../../../Compiler/Frontend/src/ast/source_unit.co). Its [subparsers](../../../Compiler/Frontend/src/parser/subs/) share a [cursor](../../../Compiler/Frontend/src/parser/cursor.co).
- For grouping and generic lookahead, see the [expression parser](../../../Compiler/Frontend/src/parser/subs/expression_parser.co) and [type parser](../../../Compiler/Frontend/src/parser/subs/type_parser.co). The [parser fixtures](../../../Compiler/Tests/Frontend/Parser/) check tree shapes, spans and diagnostics.
- Follow [symbol collection](../../../Compiler/Frontend/src/semantic/symbol_table.co), [imports](../../../Compiler/Frontend/src/semantic/imports/resolution.co) and [signatures](../../../Compiler/Frontend/src/semantic/signatures.co) before [body checking](../../../Compiler/Frontend/src/semantic/body_checker.co). The [checked program](../../../Compiler/Frontend/src/semantic/checked_program.co) records the facts used during [lowering](../../../Compiler/Backend/src/program_lowering.co).
