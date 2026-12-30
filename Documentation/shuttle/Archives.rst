.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Linking a static C library
==========================

Declare a vendor archive in the target or module that calls it. For
example, if ``meter.h`` declares ``int reading(void);`` and ``libmeter.a``
defines the function, the provider can use this ``Meter/module.k``.

.. code-block:: text

   module "Meter" api="src/api.co" {
       native "c" {
           include-dir "vendor/include"
           archive "vendor/libmeter.a"
       }
   }

In ``Meter/src/api.co``, expose the function under its Cloth name.

.. code-block:: text

   interop<C> {
       #include "meter.h"
   }
   pub fn<int> reading() = interop<C>("reading");

Link order
----------

An executable or another library requests the module with ``uses "Meter"``.
At link time, Shuttle passes all Cloth objects first, then the executable's
archives. Each library's archives come before those of its dependencies.
Within a project, target entries come before included-module entries.

List archives in linker order. If ``liba.a`` calls into ``libb.a``, list
``liba.a`` first. You can repeat an archive if a circular dependency requires
a second pass.

Use a regular static archive of relocatable native objects for the
selected target. For example, from the vendor directory run
``cc -c meter.c -o meter.o`` and ``ar rcs libmeter.a meter.o`` with
the target toolchain. Shuttle checks the members' object format and
architecture and stages the checked bytes for the linker. A missing
archive or incompatible member identifies the owner and archive path.

Distributing a prebuilt provider
--------------------------------

To ship a prebuilt ``Meter``, include its manifests, Cloth API and imported
Cloth sources, the target-specific library object and the vendor archive.
Keep the archive at the path declared in ``module.k``. Paths are relative to
the manifest that declares them.

Public generic functions need their Cloth bodies available for
specialization in the importing project. Put any C calls they need in an
exported concrete function. Each specialization can then call the compiled
library, and only a rebuild of that library requires its private C headers
and companion sources.

`Shuttle manual <index.rst>`__
