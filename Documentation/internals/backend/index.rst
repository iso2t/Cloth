.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Backend
=======

The backend turns a checked program into LLVM IR. To follow a function
through this process, start at ``ProgramLowering.run``. For an executable it
starts with the entry point. For a library it starts with the exports. It
follows the selected calls and declares each LLVM function before lowering
its body, so recursive calls can reuse the same declaration.

The driver keeps the source units alive until lowering finishes.

Building a module
-----------------

* `LLVM bindings and buffers <Module.rst>`__ — Keep references in the right LLVM context.
* `Types and the target <Target.rst>`__ — Select layouts and implement custom arithmetic.
* `Separate compilation <Libraries.rst>`__ — Encode exports and external names.
* `Object output <Output.rst>`__ — Verify the module and replace a file safely.
* `Build a standalone backend consumer <../../contributing/Backend.rst>`__

Functions and control flow
--------------------------

* `Direct calls and results <Calls.rst>`__ — Pass defaults, receivers and borrowed storage.
* `Method and state dispatch <Dispatch.rst>`__ — Select a concrete implementation.
* `Pipelines <Pipelines.rst>`__ — Capture an input once and release it on every exit.
* `Expressions and branches <ControlFlow.rst>`__ — Preserve effects and conditional jumps.
* `Assignments and grouped writes <Assignments.rst>`__ — Capture destinations before storing.
* `Preconditions and invariants <Contracts.rst>`__ — Place checks and embed diagnostic sites.
* `Ranges and loops <Ranges.rst>`__ — Lower membership, stepping and traversal.

Storage and lifetime
--------------------

* `Strings, interpolation and formatting <Text.rst>`__ — Own UTF-8 data and reserve output.
* `Fixed-size arrays <FixedArrays.rst>`__ — Project fields, rows and cells.
* `Growable arrays <GrowableArrays.rst>`__ — Track shapes, owners and snapshots.
* `Array equality <ArrayEquality.rst>`__ — Compare shapes, nullable rows and cells.
* `Class instances and ownership <Objects.rst>`__ — Bind handles and move instances.
* `Aggregate ownership <Transfers.rst>`__ — Move stored children and handle collection cleanup.
* `Numeric constraints and boxing <Constraints.rst>`__ — Check stored limits across calls.
* `Bit slices <BitSlices.rst>`__ — Read and update selected bits.
* `Lifetime and bounds checks <Checks.rst>`__ — Determine when a check can be omitted.
* `Thread confinement <Threads.rst>`__ — Identify assumptions about shared storage.

Runtime services
----------------

* `Decimal conversion and integer formatting <Numbers.rst>`__
* `Library calls, files and process termination <Intrinsics.rst>`__
* `Runtime components and C interface <../runtime/index.rst>`__

`Compiler internals <../index.rst>`__
