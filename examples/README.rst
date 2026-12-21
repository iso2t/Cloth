Examples
========

Run these projects with Shuttle from the repository root.

The `calculator <calculator/README.rst>`_ checks its arguments with
guarded returns and matches the operator to one of four arithmetic
functions. Run ``shuttle run examples/calculator -- 6 '*' 7`` to print ``42``.

The `class and enum header example <class-headers/src/main.co>`_ uses
``pub { string unit, int step }`` on both types. The ``Interval.FiveMinutes``
case supplies the unit and step for a ``Counter``. Its private ``total`` field
uses ``def<int>`` because ``advance()`` updates it.
Run ``shuttle run examples/class-headers`` to print ``5 minutes`` and ``10 minutes``.

The `current-time example <current-time/src/main.co>`_ reads the system
clock with C's ``time()`` and prints the UTC time of day with Cloth's
``println``. The match names the clock reading ``now`` and handles the
error value ``-1``. The guarded assignment adds a day's worth of seconds
only when the remainder is negative.
Run ``shuttle run examples/current-time`` to try it.
