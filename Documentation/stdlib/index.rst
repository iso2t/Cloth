.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Standard library
================

Import the library components you need at the top of each file. For example,
``using std::math;`` makes ``std::sqrt`` and ``std::PI`` available in that
file.

.. code-block:: text

   using std::console;
   using std::math;

   pub fn main() {
       std::println(std::sqrt(9.0) -> int);
   }

This prints ``3``. To use a single function without an import, write
``std::math#sqrt(9.0)``. To use a shorter name, see
`selective imports <../language/names/Imports.rst#standard-library-components>`__
and `aliases <../language/names/Aliases.rst>`__.

Text and the terminal
---------------------

* `console <console/index.rst>`__ — Print values, read a line or clear the terminal.
* `format <format/index.rst>`__ — Format numbers and text using a pattern.
* `primitive <primitive/index.rst>`__ — Search, slice and transform strings. Inspect characters and booleans.
* `strings <strings/index.rst>`__ — Convert UTF-8 bytes and parse integers.

Values and collections
----------------------

* `prelude <prelude/index.rst>`__ — Which names are available without an import?
* `values <values/index.rst>`__ — Test and unwrap nullable values.
* `results <results/index.rst>`__ — Handle a recoverable error or return it to the caller.
* `collections <collections/index.rst>`__ — Lists, maps, sets, queues, stacks and iteration.
* `memory <memory/index.rst>`__ — Move an owned value out of a binding or replace it in place.

Numbers
-------

* `numeric <numeric/index.rst>`__ — Numeric bounds, methods and formatting.
* `range <range/index.rst>`__ — Construct intervals with an open or closed upper end.
* `math <math/index.rst>`__ — Powers, division, angles and trigonometry.
* `random <random/index.rst>`__ — Draw repeatable samples from a seeded generator.
* `hash <hash/index.rst>`__ — Hash bytes or text and compute checksums.

Files and the operating system
------------------------------

* `paths <paths/index.rst>`__ — Join paths and list directories.
* `files <files/index.rst>`__ — Open, read, write, seek and close files.
* `time <time/index.rst>`__ — Read the clock and convert Unix timestamps.
* `system <system/index.rst>`__ — End the process with a status and optional message.
* `network <network/index.rst>`__ — Availability of network operations.

`Cloth documentation <../index.rst>`__
