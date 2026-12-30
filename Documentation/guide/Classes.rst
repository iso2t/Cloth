.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Keep a running count
====================

Two people are signing guests in at different desks. Both need to issue
numbers from the same guest book. A class lets them share one counter.

.. code-block:: text

   using std::console;

   typedef<class> GuestBook {
       def<int> count = 0;

       pub mt sign(string name) {
           count += 1;
           std::println(#"{count}. {name}");
       }
   }

   pub fn main() {
       def book := GuestBook::new;
       def desk := book;
       book.sign("Ada");
       desk.sign("Lin");
   }

Before you run ``shuttle run hello``, predict Lin’s number. If each desk had
a separate counter, both guests would get 1.

The output is ``1. Ada`` followed by ``2. Lin``. ``GuestBook::new`` creates
one instance. The keyword ``def`` lets Cloth infer the type of ``book``. The
next line copies the handle to that instance into ``desk``. Calling ``sign``
through either handle updates the same counter.

Inside the class, ``def<int> count = 0`` declares a mutable field. It’s
private, so code outside the class uses the public method ``sign`` to change
it. The keyword ``mt`` declares a method. When you write ``desk.sign("Lin")``,
the method runs on the instance that ``desk`` refers to.

The ``:=`` in ``def book := GuestBook::new;`` keeps ``book`` bound to that
instance. Its fields can still change.

See `fields <../language/objects/Fields.rst>`__ and
`methods <../language/objects/Methods.rst>`__.

`Next — Pass the guest book to a new owner <Ownership.rst>`__

`The Cloth guide <index.rst>`__
