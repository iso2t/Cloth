.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Method and state dispatch
=========================

The checked call records a static receiver, a contract, any concrete
method type arguments, and any state qualifier. `MethodDispatch
<../../../Compiler/Backend/src/program/dispatch.co>`_ assigns that
combination a slot. The `class table
<../../../Compiler/Backend/src/program/classes.co>`_ stores each
concrete layout and its method and state rows. A base class can need
a layout before any body allocates an instance of it.

Whenever the body queue empties, lowering resolves new class and slot pairs
against the frontend's dispatch tables. It visits concrete classes in order
of first allocation and each class's states in name order. Selected
implementations enter the queue in that order and can introduce more classes
or slots. Once dispatch adds no more bodies, lowering emits the constant
tables in the same order.

The call evaluates arguments and defaults using its static contract before
looking up the implementation on the captured handle.

Active states
-------------

Each object records its concrete descriptor and an activation for each
active state. A state row contains the callable slots provided by that
state. The runtime scans active rows for a unique implementation. A
qualified slot has entries only for its named state. A separate state
definition attached to two hosts can require two bodies, each using its
host's checked attachment facts.

Re-entry replaces one state's payload, leaving releases it, and destroying
the object releases every remaining payload. A running method holds a
snapshot of the payload it received. See the `object runtime
<../../../Compiler/Runtime/src/object.c>`_.

Reference comparison
--------------------

When comparing references through a base class or an interface, lowering
uses the checked equality candidates for the concrete receiver. The frontend
ranks these candidates as it would for a direct operator and records
competing operand types. The generated code tests the other operand's
nominal type before calling a body. A match against a competing type reports
an ambiguous overload.

Structural array comparisons use the selected element operator, preserve
operand order and stop on the first mismatch.

Indexed writes
--------------

For a checked indexed write, lowering captures the receiver and index once. It
invokes the selected validator before the read and again before the store. A
dedicated update on a class element needs only the handle captured by the
getter. See the `linked operator tests
<../../../Compiler/Tests/Frontend/Driver/operator-dispatch.test>`_.

`Backend <index.rst>`__
