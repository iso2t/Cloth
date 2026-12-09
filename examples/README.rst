Examples
========
Example projects for testing Shuttle build system as well as the compiler.

The `class header example <class-headers/src/main.co>`_ uses
``pub { string unit, int step }`` for two public, final fields.
The private ``total`` field uses ``def<int>`` because ``advance()`` updates it.
Run ``shuttle run examples/class-headers`` to print ``5 minutes`` and ``10 minutes``.

The `current-time example <current-time/src/main.co>`_ reads the system
clock with C's ``time()`` and prints the UTC time of day with Cloth's
``println``. Run ``shuttle run examples/current-time`` from the repository root.
