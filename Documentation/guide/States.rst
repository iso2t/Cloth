.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Open and close registration
===========================

Suppose one person closes the desk for a break. How can a colleague tell
whether the desk is open? Give the desk a state called ``Open``. Use one
handle to open and close the desk and the other to check its state.

.. code-block:: text

   using std::console;

   typedef<class> Desk {
       pub default state<void> Open {}
   }

   pub fn main() {
       def desk := Desk::new;
       def view := desk;
       std::println(view is Open);
       desk <- Open;
       std::println(view is Open);
       desk -> Open;
       std::println(view is Open);
   }

Run ``shuttle run hello``. The three lines are ``true``, ``false`` and
``true``.

The first test, ``view is Open``, succeeds because ``default`` activates
``Open`` when the desk is created. The ``void`` means there’s no extra data to
store with this state. Then ``desk <- Open;`` leaves the state, and
``desk -> Open;`` enters it again. Both handles refer to the same desk, so
``view`` sees both changes.

A desk could also be in a state called ``Staffed``. An object can have
several `active states <../language/states/index.rst>`__ at once. Leaving
``Open`` would leave ``Staffed`` alone.

`Next — Check a badge number <Guards.rst>`__

`The Cloth guide <index.rst>`__
