# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Exercise the seed archive format without building a compiler."""

from contextlib import redirect_stdout
from io import StringIO
import json
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from Bootstrap import seed


class SeedTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.metadata = dict(format=1, host=seed.host(), target="test-unknown-linux-gnu",
                             version="cloth test", llvm="18.1.8", revision="a" * 40)
        self.stage = self.root / "source"
        self.runtime = seed.runtime(self.metadata["target"])
        for name in (seed.COMPILER, self.runtime, f"{seed.STDLIB}/Library.co",
                     f"{seed.STDLIB}/std/prelude.co", f"{seed.STDLIB}/std/example.clib"):
            path = self.stage / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(name.encode())
        self.dest = self.root / "installed seed"
        self.enterContext(redirect_stdout(StringIO()))
        self.enterContext(patch.object(seed, "output", return_value="18.1.3"))
        self.smoke = self.enterContext(patch.object(seed, "smoke_test"))

    def pack(self):
        archive = seed.write_package(self.stage, self.metadata, self.root)
        sha, name = archive.with_suffix(".zip.sha256").read_text().split()
        self.assertEqual(name, archive.name)
        self.assertEqual(sha, seed.digest(archive))
        return SimpleNamespace(archive=archive, sha256=sha, destination=self.dest)

    def test_reproducible_round_trip_and_no_overwrite(self):
        args = self.pack()
        (self.stage / seed.COMPILER).touch()
        self.assertEqual(args.sha256, self.pack().sha256)
        seed.install(args)
        self.smoke.assert_called_once()
        manifest = json.loads((self.dest / "seed.json").read_bytes())
        for name, checksum in manifest["files"].items():
            self.assertEqual(seed.digest(self.dest / name), checksum)
        with self.assertRaisesRegex(ValueError, "already exists"):
            seed.install(args)
        self.smoke.assert_called_once()

    def test_wrong_digest_stops_before_execution(self):
        args = self.pack()
        args.sha256 = "0" * 64
        with self.assertRaisesRegex(ValueError, "SHA-256 mismatch"):
            seed.install(args)
        self.smoke.assert_not_called()
        self.assertFalse(self.dest.exists())

    def test_incompatible_host_or_llvm(self):
        for field, value, error in (("host", "another-host", "this host"), ("llvm", "19.1", "requires LLVM")):
            with self.subTest(field=field), patch.dict(self.metadata, {field: value}):
                with self.assertRaisesRegex(ValueError, error):
                    seed.install(self.pack())
        self.smoke.assert_not_called()
        self.assertFalse(self.dest.exists())

    def test_incomplete_seed(self):
        (self.stage / self.runtime).unlink()
        with self.assertRaisesRegex(ValueError, "missing"):
            seed.install(self.pack())
        self.smoke.assert_not_called()
        self.assertFalse(self.dest.exists())

    def test_invalid_archive_members(self):
        args = self.pack()
        with zipfile.ZipFile(args.archive) as z:
            original = {name: z.read(name) for name in z.namelist()}
        for name, error in ((seed.COMPILER, "checksum mismatch"), ("../outside", "unexpected seed path")):
            with self.subTest(name=name):
                contents = dict(original)
                contents[name] = b"changed"
                if name not in original:
                    metadata = json.loads(contents["seed.json"])
                    metadata["files"][name] = "0" * 64
                    contents["seed.json"] = json.dumps(metadata).encode()
                with zipfile.ZipFile(args.archive, "w") as z:
                    for member, data in contents.items():
                        z.writestr(member, data)
                args.sha256 = seed.digest(args.archive)
                with self.assertRaisesRegex(ValueError, error):
                    seed.install(args)
                self.assertFalse(self.dest.exists())
        self.smoke.assert_not_called()

    def test_failed_smoke_test_leaves_no_install(self):
        self.smoke.side_effect = ValueError("smoke failed")
        with self.assertRaisesRegex(ValueError, "smoke failed"):
            seed.install(self.pack())
        self.assertFalse(self.dest.exists())

    def test_different_stages_do_not_produce_an_archive(self):
        first = self.stage / seed.COMPILER
        second = self.root / "second"
        second.write_bytes(b"different")
        args = SimpleNamespace(compiler=first, output=self.root, shuttle="shuttle")
        with patch.object(seed, "output", return_value=self.metadata["target"]), \
                patch.object(seed, "build", side_effect=[first, second]):
            with self.assertRaisesRegex(ValueError, "executables differ"):
                seed.package(args)
        self.assertEqual(list(self.root.glob("*.zip*")), [])


if __name__ == "__main__":
    unittest.main()
