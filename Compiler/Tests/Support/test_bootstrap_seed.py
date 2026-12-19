# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Exercise release installation and staged rebuilds without network or a compiler."""

from contextlib import redirect_stderr, redirect_stdout
from io import BytesIO, StringIO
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
        self.root = Path(tmp.name).resolve()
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

    def release(self):
        inner = self.pack()
        asset = self.root / "release.zip"
        with zipfile.ZipFile(asset, "w") as bundle:
            for path in (inner.archive, inner.archive.with_suffix(".zip.sha256")):
                bundle.write(path, path.name)
        pin = dict(asset=asset.name, sha256=seed.digest(asset),
                   seed=inner.archive.name, seed_sha256=inner.sha256)
        release = dict(tag="test-release", revision=self.metadata["revision"], hosts={seed.host(): pin})
        self.enterContext(patch.object(seed, "RELEASE", self.root / "seeds.json"))
        return SimpleNamespace(archive=asset, destination=self.dest), release

    def test_download_pinned_host_once(self):
        args, release = self.release()
        seed.RELEASE.write_text(json.dumps(release))
        data = args.archive.read_bytes()
        args.archive = None
        with patch.object(seed, "urlopen", return_value=BytesIO(data)) as download:
            seed.fetch(args)
            with self.assertRaisesRegex(ValueError, "already exists"):
                seed.fetch(args)
        download.assert_called_once_with(
            "https://github.com/iso2t/Cloth/releases/download/test-release/release.zip", timeout=60)
        self.smoke.assert_called_once()
        self.assertTrue((self.dest / seed.COMPILER).is_file())

    def test_unsupported_host_does_not_download(self):
        args, release = self.release()
        seed.RELEASE.write_text(json.dumps(release))
        args.archive = None
        with patch.object(seed, "host", return_value="unknown"), patch.object(seed, "urlopen") as download:
            with self.assertRaisesRegex(ValueError, "no pinned seed"):
                seed.fetch(args)
        download.assert_not_called()
        self.smoke.assert_not_called()

    def test_release_checks_both_pins_and_revision_before_execution(self):
        args, release = self.release()
        pin = release["hosts"][seed.host()]
        for record, key, error in ((pin, "sha256", "SHA-256 mismatch"),
                                   (pin, "seed_sha256", "SHA-256 mismatch"),
                                   (release, "revision", "pinned revision"),
                                   (pin, "seed", "unexpected release asset")):
            with self.subTest(key=key), patch.dict(record, {key: "0" * 64}):
                seed.RELEASE.write_text(json.dumps(release))
                with self.assertRaisesRegex(ValueError, error):
                    seed.fetch(args)
                self.assertFalse(self.dest.exists())
        self.smoke.assert_not_called()

    def test_single_stage_builds_once_and_leaves_seed_untouched(self):
        built = self.root / "first"
        built.write_bytes(b"new compiler")
        command = ["seed.py", "rebuild", "--single-stage", "--runtime", str(self.stage / self.runtime),
                   "--output", str(self.dest)]
        with patch.object(sys, "argv", command), patch.object(seed, "SEED", self.stage), \
                patch.object(seed, "output", return_value=self.metadata["target"]), \
                patch.object(seed, "build", return_value=built) as build:
            seed.main()
        build.assert_called_once_with("shuttle", None, self.metadata["target"],
                                      self.dest / seed.STDLIB, self.dest / "lib/cloth")
        self.assertEqual((self.dest / seed.DRIVER).read_bytes(), built.read_bytes())
        self.assertEqual((self.stage / seed.COMPILER).read_bytes(), seed.COMPILER.encode())

    def test_selfhost_uses_previous_driver_and_publishes_only_on_success(self):
        previous = self.dest / seed.DRIVER
        self.dest.mkdir()
        previous.write_bytes(b"previous")
        built = self.root / "rebuilt"
        built.write_bytes(b"new compiler")
        command = ["seed.py", "rebuild", "--single-stage", "--compiler", str(previous),
                   "--runtime", str(self.stage / self.runtime), "--output", str(self.dest)]
        with patch.object(sys, "argv", command), patch.object(seed, "SEED", self.root / "missing"), \
                patch.object(seed, "output", return_value=self.metadata["target"]) as output, \
                patch.object(seed, "build", side_effect=[ValueError("build failed"), built]) as build:
            with redirect_stderr(StringIO()) as error, self.assertRaises(SystemExit):
                seed.main()
            self.assertIn("build failed", error.getvalue())
            self.assertEqual(previous.read_bytes(), b"previous")
            seed.main()
        self.assertEqual(build.call_count, 2)
        output.assert_called_with(previous, "--print-target")
        build.assert_called_with("shuttle", previous, self.metadata["target"], self.dest / seed.STDLIB,
                                 self.dest / "lib/cloth")
        self.assertEqual(previous.read_bytes(), built.read_bytes())

    def test_rebuild_uses_current_libraries_and_compares_new_stages(self):
        archive = self.root / "current.a"
        archive.write_bytes(b"updated runtime")
        args = SimpleNamespace(compiler=None, shuttle="shuttle", output=self.dest, runtime=archive, single_stage=False)
        built = self.root / "built"
        built.write_bytes(b"new compiler")
        with patch.object(seed, "SEED", self.stage), \
                patch.object(seed, "output", return_value=self.metadata["target"]), \
                patch.object(seed, "build", return_value=built) as build:
            seed.rebuild(args)
        first, second = build.call_args_list
        self.assertEqual(first.args, ("shuttle", None, self.metadata["target"],
                                      self.dest / seed.STDLIB, self.dest / "lib/cloth"))
        self.assertEqual(second.args[1].parent, self.dest)
        self.assertFalse(second.args[1].exists())
        self.assertEqual((self.dest / self.runtime).read_bytes(), archive.read_bytes())
        self.assertEqual((self.dest / seed.DRIVER).read_bytes(), built.read_bytes())
        self.assertEqual((self.stage / seed.COMPILER).read_bytes(), seed.COMPILER.encode())

    def test_rebuild_preserves_installed_seed_and_previous_compiler(self):
        previous = self.dest / seed.DRIVER
        self.dest.mkdir()
        previous.write_bytes(b"previous")
        starter = self.stage / seed.COMPILER
        args = SimpleNamespace(compiler=None, shuttle="shuttle", output=self.stage, runtime=self.stage / self.runtime,
                               single_stage=False)
        with patch.object(seed, "SEED", self.stage), \
                patch.object(seed, "output", return_value=self.metadata["target"]), \
                patch.object(seed, "build", side_effect=[starter, previous]) as build:
            with self.assertRaisesRegex(ValueError, "separate"):
                seed.rebuild(args)
            build.assert_not_called()
            args.output = self.dest
            with self.assertRaisesRegex(ValueError, "executables differ"):
                seed.rebuild(args)
        self.assertEqual(previous.read_bytes(), b"previous")
        self.assertEqual(starter.read_bytes(), seed.COMPILER.encode())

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

    def test_package_uses_installed_seed_and_current_libraries(self):
        starter = self.stage / seed.COMPILER
        current = self.root / "runtime.a"
        current.write_bytes(b"current runtime")
        rebuilt = self.root / "new compiler"
        rebuilt.write_bytes(b"rebuilt compiler")
        args = SimpleNamespace(compiler=None, output=self.root, shuttle="shuttle", runtime=current)
        with patch.object(seed, "SEED", self.stage), \
                patch.object(seed, "output", return_value=self.metadata["target"]), \
                patch.object(seed, "build", return_value=rebuilt) as build:
            seed.package(args)
        self.assertEqual(build.call_count, 2)
        self.assertIsNone(build.call_args_list[0].args[1])
        self.assertNotEqual(build.call_args_list[1].args[1], starter)
        self.assertEqual(starter.read_bytes(), seed.COMPILER.encode())
        archive, = self.root.glob("*.zip")
        with zipfile.ZipFile(archive) as bundle:
            self.assertEqual(bundle.read(seed.COMPILER), rebuilt.read_bytes())
            self.assertEqual(bundle.read(self.runtime), current.read_bytes())
            library = seed.PROJECT / "Stdlib/StandardLibrary/src/Library.co"
            self.assertEqual(bundle.read(f"{seed.STDLIB}/Library.co"), library.read_bytes())
            self.assertTrue(set(seed.LICENSES).issubset(bundle.namelist()))

    def test_different_stages_do_not_produce_an_archive(self):
        first = self.stage / seed.COMPILER
        second = self.root / "second"
        second.write_bytes(b"different")
        args = SimpleNamespace(compiler=first, output=self.root, shuttle="shuttle", runtime=self.stage / self.runtime)
        with patch.object(seed, "output", return_value=self.metadata["target"]), \
                patch.object(seed, "build", side_effect=[first, second]):
            with self.assertRaisesRegex(ValueError, "executables differ"):
                seed.package(args)
        self.assertEqual(list(self.root.glob("*.zip*")), [])


if __name__ == "__main__":
    unittest.main()
