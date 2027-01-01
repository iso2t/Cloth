.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Enums
=====

An enum defines a set of named cases. Each case has an integer *tag* and can
carry additional read-only values called its *payload*. In this example,
``Mode`` has two cases and each carries an integer called ``code``.

.. code-block:: text

   typedef<enum> Mode(pub int code = 7) { pub Off, pub On(42); }

   pub fn<int> main() {
       Mode mode = Mode.On;
       return mode.code;
   }

The tag of ``Mode.On`` is 1. Its ``code`` is 42, so the program returns 42.
The case ``Mode.Off`` has tag 0 and uses the default code of 7.
To supply a new payload each time you construct a case, use a
`variant <Variants.rst>`__.

Declaring cases and fields
--------------------------

Declare at least one case. Separate cases with commas and end each list with
a semicolon. A ``pub { ... }`` block makes every case inside it public. Cloth
assigns tags from zero in declaration order, counting private cases too.

In the header, ``Type name`` declares a private payload field. Write
``pub Type name`` to expose one field or ``pub { Type first, Type second }``
to expose several. Each case supplies values in field order, including fields
inside a group. Use ``= value`` for a default. A nullable field can default to
``null``. The older spelling ``def<Type> name`` also declares a read-only
payload field.

A field whose type is another enum can use one of that enum's accessible
cases as its default or as an explicit case argument. Here
``Theme.Light.accent`` is ``Color.Blue`` and ``Theme.Dark.accent`` is
``Color.Red``.

.. code-block:: text

   typedef<enum> Color { pub Red, pub Blue; }
   typedef<enum> Theme(pub Color accent = Color.Blue) { pub Light, pub Dark(Color.Red); }

Tags, names and constants
-------------------------

Built-in ``==`` and ``!=`` compare the tags of cases of the same enum.
Distinct cases with identical payloads still compare unequal. Casting a case
to ``int`` gives its tag. Casting a nullable enum to ``int?`` preserves
absence.

An enum constant keeps its declared type. You can select a case by name or
by its position in ``Mode::values``.

.. code-block:: text

   const usize COUNT = Mode::values::size;
   const Mode LAST = Mode::values[COUNT - 1];
   const int TAG = LAST -> int;
   const int CODE = LAST.code;
   const string LABEL = LAST::name;

Here ``LAST`` is ``Mode.On``, ``TAG`` is 1, ``CODE`` is 42, and ``LABEL`` is
``"On"``. An index outside the case list reports ``C3039`` in a constant
initializer. You can read visible payload fields of a constant case when
their types also support constants. The compiler uses the field default
if the case omits the value. User-defined operators still require runtime
evaluation.

Methods
-------

Declare an instance method with ``mt`` after the cases. The block below makes
both cases and ``getName()`` public. Inside the method, ``name`` and
``self.name`` both read the private payload field.

.. code-block:: text

   pub typedef<enum> TokenType(string name) {
       pub {
           EndOfFile("EOF"), Identifier("Identifier");
           mt<string> getName() = name;
       }
   }

   fn<string> tokenName(TokenType type) = type.getName();

Calling ``tokenName(TokenType.EndOfFile)`` returns ``"EOF"``.

A guard on a nullable field applies to both spellings. For example, if
``code`` has type ``int?``, an equality operator can start with
``return false |code == null|;``. After that check, either ``code`` or
``self.code`` can supply an ``int`` argument.

`Declarations <index.rst>`__
