.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

State methods
=============

A state can implement a method declared by its host. In the
`meter example <index.rst>`_, the ``Loaded`` state supplies the
current reading.

The host declaration ``pub state<int> ::reading();`` gives the method's
name and return type. A state provides its body with ``mt<int> reading()``.
A call written ``meter::reading()`` uses the one active state that
implements the selected method signature. Any number of other states
can be active. Ordinary class methods use the dot in ``meter.method()``.

Cloth evaluates the receiver and the call's arguments, including omitted
defaults, before selecting the body. An argument can enter or leave a
state through an alias, and the call sees the resulting set.

A `method precondition <../guards/Preconditions.rst>`_
runs after this selection. A state method with its own contract can
check its payload in the guard. For a method shared by several states,
write the guard on the host prototype, as in
``pub state<int> ::read(int? n) |n != null|;``. Every implementation
inherits it. A false precondition terminates the program. A trailing
`state guard <../guards/States.rst>`_ on the call can skip it before evaluating
the receiver or arguments.

Missing and competing implementations
-------------------------------------

Suppose only ``Playing`` implements ``track()``. A call to ``player::track()``
requires ``Playing`` to be active. If the compiler can tell that the player
has no active states or that none of them implements ``track()``, it reports
``C3130`` at the call.

If two active states implement the same signature, name the state in
the call. For example, with both ``Playing`` and ``Muted`` active,
``player::Playing::status()`` and ``player::Muted::status()`` each run
the named state's body with its own payload. A qualified call requires
that state to be active. An unqualified ``player::status()`` is ambiguous
even if one state was entered more recently.

Cloth reports a provable ambiguity or inactive qualified call as
``C3130``. If membership depends on runtime data, a missing implementation
reports ``Cloth runtime error: method is unavailable in the active state``.
Multiple matching states report
``Cloth runtime error: method is ambiguous across active states``.
Both runtime errors exit with status 1.

`States <index.rst>`__
