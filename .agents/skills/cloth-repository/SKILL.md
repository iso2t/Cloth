---
name: cloth-repository
description: Find Cloth component owners, native build and test commands, the Shuttle CLI, and contribution guides.
---

# Cloth repository

<!-- SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception -->

## Component map

| Area | Where to start |
| --- | --- |
| Compiler | The [driver](../../../Compiler/Frontend/src/main.co) parses a source unit, collects symbols and checks the program. See [frontend internals](../cloth-frontend/SKILL.md) and [Cloth syntax](../cloth-language/SKILL.md). |
| Backend | [Program lowering](../../../Compiler/Backend/src/program_lowering.co) consumes the checked program and uses the [LLVM C API](../../../Compiler/Backend/src/api.co). The [module](../../../Compiler/Backend/src/lowered_module.co) verifies IR and emits the selected output. |
| Diagnostics | The [diagnostics module](../../../Compiler/Diagnostics/src/api.co) defines the codes and calls the same C renderer as the runtime. See the [diagnostics guide](../cloth-diagnostics/SKILL.md). |
| Library and runtime | [Standard library sources](../../../Compiler/Stdlib/README.rst) and the [C runtime](../../../Compiler/Runtime/src/) ship alongside the driver. |
| Shuttle       | The Rust CLI reads KDL projects from `build.k` and included modules from `module.k`. It builds a selected executable or library with the native compiler. [Manifest guide](../../../Shuttle/README.rst) · [Crate](../../../Shuttle/Cargo.toml) · [Entry point](../../../Shuttle/src/main.rs) |
| Documentation | Project and component overviews, build instructions, and contribution guides live in `Documentation/` as reStructuredText. [Welcome](../../../Documentation/Welcome.rst) · [Code style](../../../Documentation/contributing/Code%20Style.rst) · [RFC process](../../../Documentation/contributing/RFC%20Process.rst) · [AI-assisted contributions](../../../Documentation/contributing/AI%20Agents.rst) |
| Tests | LLVM lit checks the CLI and native programs. Cargo exercises Shuttle. Python tests cover seed verification and packaging. [Test targets](../../../Compiler/Tests/Makefile) · [Testing guide](../../../Documentation/contributing/Testing.rst) |

## Build and exercise the compiler

Run GNU Make from the repository root. Use `make` on Linux, `gmake` on macOS and `mingw32-make` on Windows. The [Makefile](../../../Makefile) installs the pinned seed when needed and builds the [compiler project](../../../Compiler/build.k) using Shuttle, the current runtime and the standard library. See the [build guide](../../../Documentation/contributing/Building.rst) and [seed instructions](../../../Compiler/README.rst#install-the-first-seed).

Plain `--src` checks a UTF-8 `.co` or `.clib` file and its imports. From the repository root, check the `println`
example, then write its relocatable object and assembly listing under `build/`. All three commands return `0` on
success. [Example source](../../../Compiler/Tests/Frontend/Driver/Inputs/println.co) · [Native output guide](../../../Documentation/compiler/driver/Output.rst)

~~~powershell
.\build\cloth.exe --src Compiler/Tests/Frontend/Driver/Inputs/println.co
.\build\cloth.exe --kind executable --src Compiler/Tests/Frontend/Driver/Inputs/println.co --emit object -o build/guide-println.o
.\build\cloth.exe --kind executable --src Compiler/Tests/Frontend/Driver/Inputs/println.co --emit assembly -o build/guide-println.s
~~~

On Unix, use `./build/cloth` with the same arguments. For native library output, use
`--kind library --module-name NAME`.

`-l --src PATH` scans silently and returns `0xD00001`. `-L --src PATH` prints the token table and returns `0xD00002`.
Unix shells report these statuses as `1` and `2`, respectively. The Makefile's `run` target checks
`Compiler/Stdlib/StandardLibrary/src/Library.co` and its imports in library
mode. [CLI flags](../../../Documentation/compiler/Flags.rst) · [Return constants](../../../Compiler/Frontend/src/main.co)
