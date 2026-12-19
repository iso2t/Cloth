---
name: cloth-diagnostics
description: Trace Cloth frontend errors from their reporting sites through stable codes, source labels, and the Musubi diagnostic reporter.
---

# Cloth diagnostics

<!-- SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception -->

Start at the reporting site for the failing input. The [driver](../../../Compiler/Frontend/src/main.co) returns `1` on error. Follow the [lexer](../../../Compiler/Frontend/src/lexer/lexer.co), parser or checker to the [diagnostic registry and reporting functions](../../../Compiler/Diagnostics/src/api.co).

## Codes and labels

- Preserve published `DiagnosticCode` values. Trace the error message, source file and ordered labels. Use the [token spans](../../../Compiler/Frontend/src/token/token.co) from the original source. Their one-based UTF-8 byte columns have an exclusive end.
- The [renderer](../../../Compiler/Diagnostics/src/cde/render.c) uses [Musubi](../../../Compiler/ThirdParty/musubi/). Both the compiler and the C runtime use it. See the [reporting guide](../../../Compiler/Diagnostics/README.rst) and the [repeated import fixture](../../../Compiler/Tests/Diagnostics/repeated-import.test).

For a two-label check, pass a file containing `using shapes: Point, Point;` to `cloth --src`. The parser reports `C2010` on the repeated `Point` and identifies the first selection in a related label. Check stderr and the exit status. Adding `-L` stops after tokenization, before import validation. [Import parser](../../../Compiler/Frontend/src/parser/subs/import_parser.co) · [Build and invocation](../cloth-repository/SKILL.md)
