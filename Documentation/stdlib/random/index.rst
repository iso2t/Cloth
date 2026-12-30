.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Random numbers
==============

Import ``std::random`` and keep a mutable ``std::Random`` for a sequence of
draws. The seed and order of calls determine the results. Zero is a valid
seed. Copying the generator gives you an independent copy at the same
position in the sequence.

.. code-block:: text

   using std::random;

   pub fn<int> main() {
       def rng = std::Random.seeded(0);
       int roll := rng.nextInt(1..=6);
       int<12> offset := rng.nextInt<int<12>>(min = -20, max = 20);
       unsigned int<97> bits := rng.nextUInt();
       usize index := rng.nextUInt<usize>(0..100);
       float<16> fraction := rng.nextFloat();
       float<64> temperature := rng.nextFloat<float<64>>(-5.0..10.0);
       return roll;
   }

With seed zero, the first roll is 4. If you copy ``rng`` after that roll, each
copy continues from the same point. Use ``std::Random.seeded`` for signed
seeds and ``std::Random.seededUnsigned`` for unsigned seeds.

The generator folds wide seeds into a 64-bit SplitMix64 state. Wider results
combine consecutive words from the same stream. Use it for repeatable tests
and simulations. Its output is predictable and unsuitable for secrets.

Choosing bounds
~~~~~~~~~~~~~~~

* ``nextInt<T>()`` and ``nextUInt<T>()`` accept signed and unsigned integers
  respectively, including ``isize``, ``usize``, and widths from 1 through 65,536 bits.
  Each omitted bound defaults to the corresponding type limit.
  For example, ``rng.nextInt<int<8>>(min = 0)`` draws from 0 through 127.
  The generator combines as many words as the interval needs and retries
  excess offsets to avoid modulo bias.
* ``nextFloat<T>()`` draws from 0 inclusive to 1 exclusive. It uses 11, 24,
  or 53 random bits for ``float<16>``, ``float<32>``, or ``float<64>``.
  Custom widths use a 53-bit draw. For types wider than 64 bits,
  the generator scales the draw at the destination width.
  Both bounds must be finite. If rounding hits an excluded upper bound,
  the generator draws again.
* With separate ``min`` and ``max`` arguments, ``inclusive`` controls the upper
  bound. It defaults to ``true`` for integers and ``false`` for floats.
  All three methods also accept a range. Use ``low..high`` to exclude
  ``high`` or ``low..=high`` to include it. The lower bound is always included.

The default result types of ``nextInt``, ``nextUInt`` and ``nextFloat`` are
``int``, ``unsigned int`` and ``float`` respectively. The corresponding
``tryNext`` methods return nullable results.

Invalid and equal bounds
~~~~~~~~~~~~~~~~~~~~~~~~

If the bounds come from input, try ``tryNextInt``, ``tryNextUInt`` or
``tryNextFloat`` with the same arguments. Each returns ``null`` for reversed
bounds, empty intervals or non-finite endpoints. Pass potentially non-finite
floats separately because Cloth checks them when constructing a range. The
ordinary methods call ``std::exit(1, ...)`` on invalid bounds.

A closed interval with equal bounds returns that value. Neither invalid
bounds nor equal bounds advance the generator.

Other draws
~~~~~~~~~~~

Use ``rng.nextBool()`` for a fair coin flip. Pass a floating-point
probability of any width from 0 to 1 inclusive, as in
``rng.nextBool(0.25)``, to choose the chance of true. Probabilities 0 and 1
give a constant without advancing the stream. An invalid probability exits
with status 1.

The call ``rng.nextBytes(count)`` takes a ``usize`` and returns an
``unsigned int<8>[]``, taking each word's most significant byte first.

Drawing once from a seed
------------------------

The functions ``std::nextInt(500)``, ``std::nextUInt<usize>(42, 0..10)`` and
``std::nextFloat<float<64>>(42, min = -1.0, max = 1.0)`` each start a fresh
generator. The first argument is the seed.

The integer functions use the same type for the seed and the result. The float
function takes a signed seed. Write ``std::nextFloat<float<64>, _>(seed)`` to
infer the seed's width when specifying the float type. With a stored generator
you can choose the seed and result widths independently.

`Standard library <../index.rst>`__
