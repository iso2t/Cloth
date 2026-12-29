---
name: cloth-layout
description: Keep Cloth compiler sources organized and readable when adding features, fixing bugs, refactoring, or reviewing frontend and backend code. Guides file placement, splitting large routines, state ownership, spacing, and unused imports.
---

# Cloth compiler layout

<!-- SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception -->

Use this during feature work and bug fixes as well as cleanup. For a review
or a request to see a split first, leave files in place. Show the proposed
paths, what each file would own, and how callers would import it. For an
implementation request, keep edits within the requested scope.

## Find the owner

Read the caller and nearby implementations. Describe the new code's job in one
sentence and put it beside the code that already does that job.

- Follow the [frontend](../../../Compiler/Frontend/src/) from the parser to
  semantic checks. Put operator rules in `semantic/operators/` and call
  argument checking in `semantic/expressions/calls/`.
- Follow the [backend](../../../Compiler/Backend/src/) from program lowering
  to the operation and LLVM binding. For example, keep index checks in
  [lowering/arrays/indices.co](../../../Compiler/Backend/src/lowering/arrays/indices.co)
  and LLVM calls in `llvm/`.
- Let the directory supply context. Prefer `lowering/arrays/access.co` over
  `lowering/array_access.co`. Use lowercase `snake_case` for implementation paths.
  Create a directory when several related files need a home. Avoid generic
  buckets like `helpers/` and directories for speculative future work.
- Keep module boundaries, `module.k`, and public entry points stable during
  moves. A new folder alone needs no new module.

## Keep the main path readable

Split when a change adds an independent responsibility, repeats a sequence,
or obscures the order of operations. Use size to prioritize review. Keep a
cohesive table or a single algorithm together even when it is long.

- Keep the coordinator short enough to see the sequence and failure paths.
  [Call checking](../../../Compiler/Frontend/src/semantic/expressions/calls.co)
  delegates argument checks and dispatch to [its sibling directory](../../../Compiler/Frontend/src/semantic/expressions/calls/).
  Start with a private function for a small step used by one implementation.
- Use a struct for values that travel together, as in
  [BinaryOperands](../../../Compiler/Frontend/src/semantic/operators/operands.co).
  Use a class for shared mutable state with a clear lifetime. For example,
  [FunctionLowering](../../../Compiler/Backend/src/lowering/function.co)
  keeps bindings and ownership in separate objects.
- Follow [Code Style](../../../Documentation/contributing/Code%20Style.rst).
  Use four spaces, group related bindings, and separate setup, checks, and
  effects with blank lines. Space assignments and commas, align wrapped
  arguments, and keep operators intact. Explain invariants or evaluation
  order where a reader could otherwise change behavior by accident.

## Check the patch

Import only what a file uses. Preserve deliberate `pub using` re-exports through
established entry points such as [operators.co](../../../Compiler/Frontend/src/semantic/operators/operators.co).
For example, a caller can import several operations from that entry point.

```cloth
using semantic.operators.operators: binary, unary, cast;
```

After extracting code, check the old file and each new one for stale imports.
A field, inferred enum case, or string with the same spelling can hide an
unused import in a text search. Check aliases and whole standard library
imports as well.

From the repository root, run the [read-only review](scripts/review.py)
on the affected files or directories when a compatible compiler is available.

```sh
python3 .agents/skills/cloth-layout/scripts/review.py Compiler/Frontend/src/semantic/expressions/calls.co
```

It runs `build/cloth -P` (override with `--compiler PATH`) and ranks the
largest files and routines. Confirm import suggestions against the source.
The helper skips public, grouped, and wildcard imports. It cannot resolve
shadowing or distinguish multiple whole `std` imports. Inspect those cases
manually, or do the whole review by hand if the compiler is unavailable.

After moves, search for old dotted imports and file paths in code, tests,
scripts, skills, and documentation. Check the diff and run `git diff --check`.
For compiler edits, follow the [testing guide](../../../Documentation/contributing/Testing.rst)
for affected fixtures and `make test BOOTSTRAP_QUICK=1`. For broad refactors,
compare diagnostics and exit status with a saved compiler using
`make test-parity PARITY_REFERENCE=PATH` and verify self-hosting with
`make test-bootstrap`. Preserve source spans, evaluation order, ownership
effects, and public signatures during cleanup.
