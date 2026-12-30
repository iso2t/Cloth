.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Local type inference
====================

Use ``def`` to take a binding's type from the value it receives.
In ``def count = 3;``, ``count`` has type ``int``. The binding is
mutable. Later assignments must fit that type.

If ``find()`` returns ``string?``, ``def label = find();`` declares a nullable
string. Even when ``find()`` returns ``null``, the compiler knows the type
from the function’s declaration. With a bare ``null`` you must provide the
type yourself, as in ``string? label = null;``.

For a group introduced by ``def``, each name takes the type of its own
result. For example, ``def label, enabled = "save", true;`` binds a
string and a boolean. A shared literal can take a distinct width from
each explicitly typed destination. See `Grouped declarations
<../bindings/Variables.rst#receiving-several-results>`_.

When calling a generic function, the destination can itself supply a
missing type. See `Type argument inference <../generics/Inference.rst>`_.

`Types <index.rst>`__
