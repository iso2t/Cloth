.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Files
=====

Import ``std::files`` and pass a string or a `Path <../paths/index.rst>`__
to ``File::new``. This saves the path. Call ``open`` to start reading or
writing.

.. code-block:: text

   using std::files;

   fn<string?> load(string name) {
       def file = std::File::new(name);
       if (file.open() != null) return null;
       string contents := file.readString();
       file.close();
       return contents;
   }

On success, ``file.open()`` returns ``null`` and ``load`` reads the file. If
``file.open()`` returns an error, ``load`` returns ``null`` to its caller. The
call to ``readString`` requires valid UTF-8. To handle read errors yourself,
use ``read`` or ``readResult``.

Opening a stream
----------------

Use ``file.open()`` or ``file.open(FileMode.Read)`` to open an existing file
for binary reading. Use ``file.open(FileMode.Write)`` to create a file or
**truncate an existing file immediately**.

Both modes return ``null`` on success. Opening an already-open ``File``
returns ``FileError.AlreadyOpen`` and preserves its contents and position.
Other open errors are ``InvalidPath``, ``NotFound``, ``PermissionDenied`` and
``OpenFailed``.

Reading bytes and text
----------------------

``file.read(maxBytes)`` returns a nullable byte array and a nullable error.
At end of file it returns an empty byte array and ``null``. On a write-only
stream it returns ``(null, FileError.ReadFailed)``.

The limit is a ``usize`` byte count. The result types are
``unsigned int<8>[]?`` and ``FileError?``. Call ``read()`` without a
limit to read the remaining bytes.

``readString(usize maxBytes)`` and ``readString()`` return a ``string``.
A read failure or malformed UTF-8 ends the process with status 1. A
byte limit can cut a multibyte character in two. To recover from either
error, read bytes and call `decodeUtf8 <../strings/index.rst#encoding-and-decoding-utf-8>`__.

Reading with a result
---------------------

``readResult(usize maxBytes)`` and ``readResult()`` return a single
``std::Result<unsigned int<8>[], std::FileError>``. They read from the
current position with the same limits as ``read``. A zero limit or the
end of the stream produces ``.Ok`` with an empty byte array. A closed
file produces ``.Err(std::FileError.NotOpen)`` and a write-only stream
produces ``.Err(std::FileError.ReadFailed)``.

Use ``std::try`` to pass a read failure to the caller. This function
consumes the remaining bytes. The caller opens and closes the file.

.. code-block:: text

   using std::files;
   using std::results;

   fn<std::Result<usize, std::FileError>> remaining(std::File file) {
       def bytes := std::try(file.readResult());
       return .Ok(bytes::size);
   }

See `results <../results/index.rst>`__ for handling the two cases.

Writing, seeking and closing
----------------------------

``file.write(bytes)`` writes an ``unsigned int<8>[]`` at the current byte
position. It returns ``null`` when the stream accepts the whole array,
including an empty array. A write to a read-only stream or a failed write
returns ``FileError.WriteFailed``. A partial write can leave a prefix of the
array in the file. Check the result of ``close()`` as well, because output
can be buffered.

``file.seek(byteOffset)`` takes an ``int<64>`` byte offset from the start
of the file. It returns ``null`` on success and clears the end-of-file
indicator. After ``file.seek(1)``, the next ``file.read(1)`` reads the
second byte. Seeking past the end of a regular file leaves the next read
empty. A negative offset or a stream that rejects the seek produces
``FileError.SeekFailed``.

The call to ``file.close()`` releases the stream. It returns ``null`` on
success or ``FileError.WriteFailed`` if flushing or closing the output stream
fails. Destroying a ``File`` also closes an open stream.

On a closed file, ``close()``, ``seek(byteOffset)`` and ``write(bytes)``
return ``FileError.NotOpen``. A read returns ``(null, FileError.NotOpen)``.
Reopening the file starts at the first byte.

`Standard library <../index.rst>`__
