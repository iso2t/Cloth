.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Project and module manifests
============================

A project has one ``build.k``. Each included directory has a
``module.k``. Both files use KDL v2. Strings are quoted and boolean
properties use ``#true`` and ``#false``. Shuttle reports an unknown
node or property at its location in the manifest.

The smallest project has a name and one target. Save this as
``build.k`` next to a ``src`` directory containing ``main.co``.

.. code-block:: text

   project "viewer" {
       target "executable" entry="src/main.co"
   }

The project name must be a single filename. The optional ``version``
property takes a string, as in ``project "viewer" version="0.1.0"``.
Project paths are relative to ``build.k``.

Targets
-------

Each ``target`` has a kind, an optional ``name`` and a source of code.
The name selects an output file. Omitting it uses the project name
and makes that target the default. Target names must be unique.

``target "executable" entry="src/main.co"``
   Build a program. The entry is required and must define
   `main <../compiler/driver/EntryPoint.rst>`__. Executables do not
   accept a ``module`` property.
``target "library" entry="src/api.co" module="View"``
   Build a library from an entry file. The import name defaults to the
   project name and must be a Cloth identifier. If the project name
   contains a hyphen, set ``module`` explicitly.
``target "library" module="View"``
   Use an included module's API or a `generated binding <Bindings.rst>`__.
   A library needs at least one of ``entry`` and ``module``. Two targets
   cannot export the same module.

An entry path must be relative and resolve to a file under the project's
or an included module's ``src/``. The target also inherits settings from
the module that owns its entry.

Project settings
----------------

``include "View"``
   Read ``View/module.k``. Each included directory must be a direct
   child of the project and may appear once.
``dependency "View" path="../viewer"``
   Locate a `library in another project <Dependencies.rst>`__. An optional
   ``prebuilt`` property defaults to ``#false``.
``output "out"``
   Set the `output directory <Build.rst#output-paths>`__. The default is
   ``build``. Declare at most one output directory.
``bootstrap-seed "tools/cloth"``
   Select a `bootstrap compiler <Toolchain.rst#bootstrap-compiler>`__
   for this project. The root manifest can name one seed.

Module settings
---------------

A module declares a Cloth identifier and optionally an API file,
as in ``module "View" api="src/api.co"``. The API path is relative
to ``module.k``. An implementation module can supply an executable
entry without exporting a library API.

Both a module and a target can contain ``uses "Name"`` once per
dependency and one `native "c" block <C.rst>`__. A ``uses`` entry
makes a dependency available to the compiler. The Cloth file still
needs a `using declaration <../language/names/Imports.rst>`__
to bring names into scope. See `the calculator manifests <Targets.rst>`__
for an example.

`Shuttle manual <index.rst>`__
