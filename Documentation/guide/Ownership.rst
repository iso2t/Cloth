.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Pass the guest book to a new owner
==================================

If two names refer to the same guest book, when does Cloth close it? One of
them is the *owner*. When the owner releases the book, Cloth runs its
destructor.

The destructor, ``~GuestBook``, prints the title when the book closes. Will it
print before or after ``Done``?

.. code-block:: text

   using std::console;
   using std::memory;

   typedef<class> GuestBook(pub string title) {
       pub ~GuestBook { std::println(#"Closing {title}"); }
   }

   fn show(GuestBook book) { std::println(book.title); }

   pub fn main() {
       def book := GuestBook::new("Friday");
       show(book);
       show(std::move(book));
       std::println("Done");
   }

Run ``shuttle run hello``. The two calls to ``show`` both print ``Friday``.
Then you see ``Closing Friday`` **before** ``Done``.

On the first call, ``show(book)``, the parameter is an alias. It can read the
title, and ``main`` still owns the book when ``show`` returns.

On the second call, ``std::move(book)`` transfers ownership to the parameter.
The parameter goes out of scope at the end of ``show``, so the destructor runs
there. You can’t use the original ``book`` again after the move.

Replace the second call with another ``show(book)`` and run the program again.
Now ``main`` keeps the book until it returns, and ``Closing Friday`` appears
after ``Done``.

See `passing ownership <../language/ownership/Parameters.rst>`__
and `destructors <../language/ownership/Destruction.rst>`__.

`Next — Update a counter through a reference <References.rst>`__

`The Cloth guide <index.rst>`__
