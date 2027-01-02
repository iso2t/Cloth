.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Destruction
===========

Destruction starts with the concrete class and proceeds through each base
class, even when the owner has a base or interface type. Each destructor
runs once. It can read its own fields through ``self``. An outside alias
cannot access the instance during destruction. Saving ``self`` elsewhere
in the destructor creates a visitor that expires with the instance.
The compiler also reports ``C3092`` when a discarded ``std::move(owner)``
or ``list.removeAt(i)`` destroys a known instance before a later access.

Automatic cleanup
-----------------

Use a narrower scope when an instance should expire before a function
returns. Any number of aliases can refer to it while its owner lives.

.. code-block:: text

   using std::console;
   using std::memory;

   typedef<class> Enemy(pub def<int> health) {
       pub ~Enemy { std::println(health + 100); }
   }

   pub fn<int> main() {
       def enemy := Enemy::new(40);
       def first := enemy;
       def second := enemy;
       if (true) {
           def owner := std::move(enemy);
           first.health += 1;
           second.health += 1;
           std::println(owner.health);
       }
       std::println(0);
       return 0;
   }

Both aliases still reach the same instance after the move. The program
prints ``42``, then the destructor prints ``142`` when the inner block ends.
The final line is ``0``. Reading either alias afterward fails, and the
compiler reports ``C3092`` when the inner owner definitely ends the
instance's lifetime. A block expression can return its local owner
to an enclosing binding.

The owner releases its value automatically at scope exit. Writing
``self::delete`` in a destructor reports ``C3043`` because ``delete`` is an
unknown provider. The standard library declares no ``free`` function. Like any
other function name, ``free`` must be in scope before you call it.

Scope exit and process termination
----------------------------------

Returning from ``main`` runs the same cleanup as returning from any other
function. This includes owned arguments, local instances, list entries
and the children they own. A ``break`` or ``continue`` cleans up only the
scopes it leaves.

``std::exit(code)`` and ``std::exit(code, reason)`` end the process without
unwinding the active scopes. Even ``std::exit(0)`` skips user destructors
for the owners still alive. Return a status from ``main`` when your
program relies on that cleanup. See `Ending the process
<../../stdlib/system/index.rst>`_.

`Ownership <index.rst>`__
