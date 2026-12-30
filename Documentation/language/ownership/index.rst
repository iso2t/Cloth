.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Ownership
=========

Each class instance has one owner. Copying its handle gives another
name access to the same instance. The copy is an alias and cannot keep
the instance alive. Use ``std::move`` to transfer responsibility for
destroying the instance.

Lifetime
--------

* `Owners <Owners.rst>`__ and the effect of rebinding a local.
* `Aliases <Aliases.rst>`__ and access after destruction.
* `Lifetimes <Lifetimes.rst>`__ of temporaries, locals and borrowed storage.
* `Destruction <Destruction.rst>`__ order, scope exit and process termination.

Transferring values
-------------------

* `Moving an instance <Moving.rst>`__ out of a local, field or array element.
* `Passing ownership <Parameters.rst>`__ to a function.
* `Returning an instance <ReturnValues.rst>`__ to the caller.
* `Class fields, structs and arrays <AggregateOwnership.rst>`__ that own other instances.
* `Ownership in collections <Collections.rst>`__
* `Thread boundaries <ThreadBoundaries.rst>`__ and calls into native code.

`Language reference <../index.rst>`__
