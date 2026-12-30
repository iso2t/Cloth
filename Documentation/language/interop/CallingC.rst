.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Scalar arguments and results
============================

A C binding is a top-level function whose parameters are all required. For 8-,
16-, 32- and 64-bit integers, use ``int<N>`` for C's ``intN_t`` and
``unsigned int<N>`` for ``uintN_t`` from ``<stdint.h>``. The same
correspondence applies to results. For example, suppose a header declares
``uint16_t read_sample(int8_t channel);``.

.. code-block:: text

   fn<unsigned int<16>> sample(int<8> channel) = interop<C>("read_sample");

Clang checks the underlying C type of each typedef. On x86-64, the GNU
toolchains use ``long`` for ``int64_t`` on Linux and ``long long`` on Windows.
Plain C ``char`` is a distinct type from both ``signed char`` and
``unsigned char``.

Sizes and offsets
-----------------

Cloth ``usize`` matches C ``size_t`` for parameters and results. Its width
follows the target selected by ``--target-bits``. For example, a header
declaring ``size_t meter_advance_count(size_t start, unsigned int step);``
can supply a named binding. If the header also declares
``const char *meter_label(void);``, a braced body can measure that C string
and return its ending byte offset to Cloth.

.. code-block:: text

   interop<C> {
       #include "meter.h"
       #include <string.h>
   }
   fn<usize> advance(usize start, unsigned int<32> step) = interop<C>("meter_advance_count");
   fn<usize> labelEnd(usize start) = interop<C> { return start + strlen(meter_label()); };

C typedefs of ``size_t`` work in the same binding. When a header spells out
the integer type, it must match the target's typedef. For example, on x86-64
the GNU toolchains use ``unsigned long`` on Linux and ``unsigned long long``
on Windows.

Floating-point values
---------------------

Cloth ``float`` and ``float<32>`` match C ``float``. Cloth ``float<64>``
matches C ``double``. Clang checks that the target provides binary32 or
binary64 for each width the binding uses. For example, ``<math.h>`` exposes
a function at each precision for stepping to the next representable value.

.. code-block:: text

   interop<C> {
       #include <math.h>
   }
   fn<float> nextSample(float value, float toward) = interop<C>("nextafterf");
   fn<float<64>> nextReading(float<64> value, float<64> toward) = interop<C>("nextafter");

Starting at 1.0 and stepping toward 2.0 moves farther in single precision.
Link the math library after the object with ``cc main.o -lm -o answer``.
For a comparison that needs double precision, give the expected Cloth value
a type, for example ``float<64> expected = 16777217.0;``.

Booleans
--------

Cloth ``bool`` matches C ``_Bool``, including ``bool`` from ``<stdbool.h>``.

Functions without arguments or results
--------------------------------------

Use ``fn<void>`` for a function returning C ``void``. A zero-argument C
function needs a prototype such as ``int status(void);``. A named binding can
also refer to a ``static inline`` function defined in a header.

For buffers, see `Passing bytes <Buffers.rst>`_.

`Interop <index.rst>`__
