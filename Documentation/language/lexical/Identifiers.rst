.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Identifiers
===========

Names such as ``count``, ``_index`` and ``café2`` are identifiers. A name
cannot start with a digit or be a `reserved word <Keywords.rst>`_.

Names are case-sensitive. ``Count`` and ``count`` are distinct. The two
spellings of ``café``, one with a single ``é`` and one with ``e`` followed by
a combining acute accent, name the same declaration. Diagnostics show the
spelling you wrote.

Cloth follows Unicode 18.0.0, `Unicode Standard Annex #31
<https://www.unicode.org/reports/tr31/tr31-45.html>`_, profile R1-2. An
identifier starts with ``_`` or an ``XID_Start`` character. Each remaining
character must be an ``XID_Continue`` character. Cloth compares names in NFC
(R4) with no normalization exclusions.

The underscore
--------------

A single ``_`` has a special meaning. It discards a result in a binding,
requests inference in a type argument list and stands for the incoming value
in a `pipeline stage <../expressions/Pipelines.rst>`_. In ``when _`` it
matches any value. To refer to that value in the arm, `name the match
subject <../control-flow/Match.rst#naming-the-subject>`_.

`Lexical <index.rst>`__
