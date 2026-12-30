.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Clocks and calendar dates
=========================

Import ``std::time``. Use ``std::now()`` for an absolute Unix timestamp
in seconds. Use ``std::localTime()`` for a calendar date on this machine.

.. code-block:: text

   using std::time;

   fn<string> epoch() = std::fromUnix(0, 0)::str;

``epoch()`` returns ``"1970-1-1 0:0:0"``. The ``DateTime`` formatter
uses decimal fields without leading zeros or a time zone suffix.

Time and offsets
----------------

``now()`` and ``localNow()`` return ``int<64>``. The latter adds the
host's current local offset, including daylight saving time, so that
decoding the result with zero offset gives local clock fields. A failed
clock or zone lookup returns zero.

``fromUnix(int<64> current, int<64> offset)`` adds the offset in seconds
and returns a ``DateTime``. Pass zero to decode a Unix timestamp in UTC.
``fromUnix()`` uses ``now()`` and offset zero. ``fromUnix(-1, 0)`` gives
the final second of 1969.

``localTime(int<64> offset)`` shifts the current local clock by the
given number of seconds and returns a ``DateTime``. ``localTime()``
passes zero. The calculation uses the offset in effect **now**, even
if the shift crosses a daylight saving boundary. A clock or zone error
returns the Unix epoch regardless of the requested shift.

Calendar fields
---------------

``DateTime`` is a struct with public unsigned fields. ``year`` is
an ``unsigned int``, ``month`` uses 4 bits, ``day`` and ``hour`` use 5,
``minute`` and ``second`` use 6 and ``weekday`` uses 3.
Months and days start at one. Hours run from 0 through 23.

``getDay(int day)`` returns a ``Day`` with public ``int index`` and
``string name`` fields. In weekday order its cases are ``SUNDAY`` (0),
``MONDAY``, ``TUESDAY``, ``WEDNESDAY``, ``THURSDAY``, ``FRIDAY`` and
``SATURDAY`` (6). Indices below zero give Sunday and indices above six
give Saturday. For example, ``std::getDay(4).name`` is ``"Thursday"``.

`Standard library <../index.rst>`__
