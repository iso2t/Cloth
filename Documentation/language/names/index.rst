.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Names and visibility
====================

In ``using std::console: println;``, ``std`` is a namespace, ``console``
identifies a file and ``println`` names a function. The import lets you call
``std::println``. The declaration of ``println`` must be public for another
file to import it.

Finding a declaration
---------------------

* `Namespaces and namespace blocks <Namespaces.rst>`__
* `Import paths, selections and public imports <Imports.rst>`__
* `Renaming an import or opening selected names <Aliases.rst>`__
* `Private and public declarations <Visibility.rst>`__
* `Local names and fully qualified access <NameResolution.rst>`__

`Language reference <../index.rst>`__
