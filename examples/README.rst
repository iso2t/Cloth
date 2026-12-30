.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Examples
========

Run these projects with Shuttle from the repository root.

Command-line arguments
----------------------

Run ``shuttle run examples/calculator -- 6 '*' 7`` to print ``42``. The
`calculator <calculator/README.rst>`_ checks its arguments with guarded
returns and matches the operator to one of four arithmetic functions.

Classes and enums
-----------------

Run ``shuttle run examples/class-headers`` to print ``5 minutes`` and
``10 minutes``. In the `class and enum header example
<class-headers/src/main.co>`_, the enum and the class both declare
``pub { string unit, int step }``. The case ``Interval.FiveMinutes`` supplies
the unit and step for a ``Counter``. Its private ``total`` field uses
``def<int>`` because ``advance()`` updates it.

Calling C
---------

Run ``shuttle run examples/current-time`` to print the UTC time of day. The
`current-time example <current-time/src/main.co>`_ calls C's ``time()`` and
names the clock reading ``now`` in a match. One arm handles the error value
``-1``. A guarded assignment adds a day's worth of seconds only when the
remainder is negative.

See `running a project <../Documentation/shuttle/Run.rst>`__ for command-line options.
