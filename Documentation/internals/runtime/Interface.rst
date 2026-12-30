.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Calling the runtime from C
==========================

When updating C callers, use the current `runtime headers
<../../../Compiler/Runtime/include>`_.

* Pass a ``ClothRowLayout`` to rectangular array operations.
* For owned class storage, initialize a ``uint64_t owner`` to zero. Bind
  the result of ``cloth_rt_object_create`` with
  ``cloth_rt_object_bind(&owner, handle, 1)``. Keep the slot at the same
  address until ``cloth_rt_object_cleanup(&owner, 0)`` destroys the instance
  and clears the slot. See the `native cleanup test
  <../../../Compiler/Tests/Frontend/Driver/Inputs/runtime-sizes.c>`_.
* Query a specific active state with ``cloth_rt_object_has_state`` and
  its tag. An object can have several active states at once.
* Use ``cloth_rt_number_box_owned`` and ``cloth_rt_number_constrain_owned``
  for numeric boxes. Each nonzero result owns one reference, even when
  two calls return the same handle. Use ``cloth_rt_number_retain`` for an
  extra copy and ``cloth_rt_number_drop`` for each reference you release.
* Use ``cloth_rt_text_substring`` with character indices to extract a string
  slice. The `standard library
  <../../../Compiler/Stdlib/StandardLibrary/src/std/primitive.co>`_ handles
  trimming, prefix and suffix removal, case conversion and replacement.
  The `native text test
  <../../../Compiler/Tests/Frontend/Driver/Inputs/text-construction.c>`_
  shows how to measure the UTF-8 result and fill one reservation with
  mapped scalars and slices.
* Pass the source location to ``cloth_rt_report_exit_at`` for exit diagnostics.

For object file version requirements, see `runtime compatibility
<../../compiler/driver/Linking.rst#runtime-compatibility>`__.

`Runtime <index.rst>`__
