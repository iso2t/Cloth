.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Paths and directories
=====================

Import ``std::paths``. Construct and join paths before opening a
`file <../files/index.rst>`__ or querying the file system.

The function ``pathOf(string spelling)`` returns a ``Path`` with the supplied
text in its public ``spelling`` field. Calling
``pathOf("assets").join("logo.png")`` produces a new path spelled
``assets/logo.png``.

Joins use ``/`` as the separator. If the base already ends in ``/``, the join
uses that separator. If the child starts with ``/``, it replaces the whole
base. Joining an empty component leaves the other spelling intact. Components
such as ``.`` and ``..`` keep their spelling.

Testing a path
--------------

``path.isDirectory()`` looks up the path and returns a ``bool?``. It returns
``true`` for a directory and ``false`` for a regular file or a missing path.
Other lookup errors return ``null``, including denied access, an empty
spelling, or a spelling containing a NUL.

An `exhaustive match <../../language/control-flow/Patterns.rst#exhaustiveness-and-reachability>`_
can give each of the three results its own message.

.. code-block:: text

   using std::paths;

   fn<string> describe(std::Path path) = path.isDirectory()... {
       when true = "directory";
       when false = "file or missing path";
       when null = "lookup failed";
   };

Listing a directory
-------------------

The result of ``path.entries()`` is a ``string[]?``. The array contains the
names of the directory's immediate children in unspecified order. It skips
``.`` and ``..`` and includes other names beginning with a dot. Use
``path.join(name)`` to build a child's path.

An empty directory gives ``[]``. A missing path, a regular file or a name that
Cloth cannot represent as a string gives ``null``. The search closes before
the call returns. Failure to open, read or close the directory also gives
``null``.

`Standard library <../index.rst>`__
