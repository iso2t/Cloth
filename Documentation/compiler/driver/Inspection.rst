.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Inspecting a source file
========================

Save the following line in ``square.co``. Use a final newline to match
the source positions below.

.. code-block:: text

   pub fn<int> square(int n) = n * n;

With ``cloth --src square.co`` the compiler checks the whole program as
a library. A successful check prints nothing. To examine the input
at an earlier stage, pass an inspection flag. A bare path with no
other options prints tokens. For the two lexer modes and their exit
statuses, see `lexer modes <../Flags.rst#lexer-modes>`__.

Inspect declarations
--------------------

``cloth -S --src square.co`` prints declarations in scope order.
``--symbols`` is an alias for ``-S``. The span here covers the name.

.. code-block:: text

   Symbols: square
     public Function square(int n) -> int [1:13-1:19]

This step detects conflicting declarations and groups overloads. It
stops before resolving imports or checking bodies, so you can inspect
a file even if a dependency is missing.

Read the tree
-------------

``cloth -P --src square.co`` prints the syntax tree. Indentation shows
parent and child nodes. In the multiplication, both operands are
expressions that read ``n``.

.. code-block:: text

   SourceUnit [1:1-2:1]
     FunctionDeclaration: square [1:1-1:34]
       Modifier: pub [1:1-1:4]
       ReturnType: int [1:8-1:11]
       Parameter: n [1:20-1:25]
         TypeReference: int [1:20-1:23]
       ExpressionBody [1:27-1:34]
         BinaryExpression: * [1:29-1:34]
           NameExpression: n [1:29-1:30]
           NameExpression: n [1:33-1:34]

Lines and UTF-8 byte columns start at one. The end position is exclusive.
The driver prints a tree or table only after the requested stage succeeds.

Inspect ownership
-----------------

Save these definitions in ``ownership.co``.

.. code-block:: text

   using std::memory;
   pub typedef<class> Item;
   pub fn<Item> relay(Item x) = x;
   pub fn take(bool yes, Item x) { if (yes) std::move(x); }

Run ``cloth --print-ownership --src ownership.co``. The compiler checks
imports and callable bodies first. It prints facts about the entry file
only after a successful check.

.. code-block:: text

   public relay(Item x) -> Item
     accepts owner x
     result 1 same instance as x
   public take(bool yes, Item x)
     accepts owner x
     requires owner x when yes
     possible transfer x
     possible release x

Both functions can receive ownership. Only ``take`` requires it, and only
when the consuming path is feasible. The result of ``relay`` depends on what
the caller supplies. A repeated fresh owner number denotes one allocation
shared by multiple results. A line beginning with ``possible`` describes
something that may happen. Unknown results retain runtime checks.

The listing includes checked generic specializations. It is intended for
inspection and can change between compiler releases. It cannot be combined
with object, assembly or LLVM IR output.

From the checkout, run ``python3 scripts/docs/api.py ownership.co`` to
generate public API notes from the same checked facts. The output omits
private declarations, possible effects and guarantees that depend on a
particular specialization.

.. code-block:: text

   ``relay(Item x) -> Item``

   * ``result 1 same instance as x``

   ``take(bool yes, Item x)``

   * ``requires owner x when yes``

Other development options
-------------------------

``--check`` and ``-C`` explicitly select checking. They also accept a
positional path. With an output option, a positional source without a
kind or module name defaults to an executable. Prefer ``--src`` and an
explicit ``--kind`` in build scripts.

The driver also accepts ``--target TRIPLE`` for toolchain builds that
supply a target triple. Keep the selected pointer width consistent with
the triple. The tree, symbol and explicit checking flags are omitted from ``--help``.

`Driver <index.rst>`__
