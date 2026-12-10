Examples
========
Example projects for testing Shuttle build system as well as the compiler.

The `class and enum header example <class-headers/src/main.co>`_ uses
``pub { string unit, int step }`` on both types. The ``Interval.FiveMinutes``
case supplies the unit and step for a ``Counter``. Its private ``total`` field
uses ``def<int>`` because ``advance()`` updates it.
Run ``shuttle run examples/class-headers`` to print ``5 minutes`` and ``10 minutes``.

The `current-time example <current-time/src/main.co>`_ reads the system
clock with C's ``time()`` and prints the UTC time of day with Cloth's
``println``. Run ``shuttle run examples/current-time`` from the repository root.
