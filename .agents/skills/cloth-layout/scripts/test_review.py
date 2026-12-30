# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Check import suggestions against the compiler's printed AST."""

from pathlib import Path
import tempfile
import unittest

from review import DEFAULT_COMPILER, candidates, parse


class ImportTests(unittest.TestCase):
    def unused(self, source):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "example.co"
            path.write_text(source, encoding="utf-8")
            return list(candidates(parse(DEFAULT_COMPILER, path)))

    def test_renamed_call_and_unused_sibling(self):
        self.assertEqual(self.unused("""\
using std::console: println, input;
using namespace std: show = println;
pub fn main() { show("hello"); }
"""), [(1, "std::input")])

    def test_opening_before_aliased_import(self):
        self.assertEqual(self.unused("""\
using namespace fs: { FilePath = NativePath, pathOf };
using fs = std::paths: { NativePath = Path, pathOf };
fn<FilePath> home() = pathOf("home");
"""), [])

    def test_whole_namespace_openings(self):
        for suffix in ("", ": *"):
            with self.subTest(suffix=suffix):
                self.assertEqual(self.unused(f"""\
using std::console: println, input;
using namespace std{suffix};
pub fn main() {{ println("hello"); }}
"""), [(1, "std::input")])


if __name__ == "__main__":
    unittest.main()
