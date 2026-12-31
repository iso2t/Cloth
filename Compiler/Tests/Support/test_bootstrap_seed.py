# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Exercise release installation and staged rebuilds without network or a compiler."""

import json
import os
import subprocess
import sys
import tempfile
import unittest
import zipfile
from contextlib import redirect_stderr, redirect_stdout
from io import BytesIO, StringIO
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import ANY, patch
from urllib.error import HTTPError

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from Bootstrap import seed


class SeedTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name).resolve()
        self.metadata = dict(
            format=1, host=seed.host(), target="test-unknown-linux-gnu",
            version="Cloth Compiler v0.1.7", llvm=seed.LLVM_VERSION,
            clang=seed.LLVM_VERSION, revision="a" * 40
        )
        self.stage = self.root / "source"
        self.runtime = seed.runtime(self.metadata["target"])
        for name in (seed.COMPILER, self.runtime, f"{seed.STDLIB}/Library.co",
                     f"{seed.STDLIB}/std/prelude.co",
                     f"{seed.STDLIB}/std/example.clib"):
            path = self.stage / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(name.encode())
        self.dest = self.root / "installed seed"
        self.enterContext(redirect_stdout(StringIO()))
        self.output = self.enterContext(
            patch.object(seed, "output", side_effect=self.tool_output)
        )
        self.smoke = self.enterContext(patch.object(seed, "smoke_test"))

    def tool_output(self, tool, *args):
        if tool == seed.LLVM_CONFIG:
            return seed.LLVM_VERSION
        if tool == os.environ.get("CLOTH_CLANG", "clang"):
            return f"clang version {seed.LLVM_VERSION} (test)"
        if tool == "git":
            return self.metadata["revision"]
        if args == ("--version",):
            return self.metadata["version"]
        self.assertEqual(args, ("--print-target",))
        return self.metadata["target"]

    def pack(self):
        archive = seed.write_package(self.stage, self.metadata, self.root)
        sha, name = archive.with_suffix(".zip.sha256").read_text().split()
        self.assertEqual(name, archive.name)
        self.assertEqual(sha, seed.digest(archive))
        return SimpleNamespace(archive=archive, sha256=sha, destination=self.dest)

    def release(self):
        inner = self.pack()
        asset = self.root / f"bootstrap-seed-{self.metadata['host']}.zip"
        with zipfile.ZipFile(asset, "w") as bundle:
            for path in (inner.archive, inner.archive.with_suffix(".zip.sha256")):
                bundle.write(path, path.name)
        pin = dict(
            asset=asset.name, sha256=seed.digest(asset),
            seed=inner.archive.name, seed_sha256=inner.sha256
        )
        release = dict(
            tag="test-release",
            revision=self.metadata["revision"],
            hosts={self.metadata["host"]: pin}
        )
        args = SimpleNamespace(
            archive=asset,
            manifest=self.root / "seeds.json",
            destination=self.dest,
            update=False
        )
        args.manifest.write_text(json.dumps(release))
        return args, release

    @patch.dict(os.environ, GITHUB_TOKEN="test-token")
    def test_download_latest_attested_host_once(self):
        args, release = self.release()
        calls = []
        base = "https://github.com/iso2t/Cloth/releases/download/test-release/"
        responses = {seed.LATEST: b'{"tag_name":"test-release"}',
                     base + "seeds.json": args.manifest.read_bytes(),
                     base + "seeds.json.sigstore.json": b"bundle",
                     base + args.archive.name: args.archive.read_bytes()}

        def download(url, timeout):
            if not calls:
                self.assertEqual(url.get_header("Authorization"), "Bearer test-token")
                url = url.full_url
            calls.append(url)
            return BytesIO(responses[url])

        def verify(command, check):
            self.assertTrue(check)
            self.assertEqual(command[:3], ["gh", "attestation", "verify"])
            self.assertEqual(command[3].read_bytes(), responses[base + "seeds.json"])
            self.assertEqual(command[5].read_bytes(), b"bundle")
            self.assertEqual(
                command[6:], ["--repo", "iso2t/Cloth", "--signer-workflow",
                              "iso2t/Cloth/.github/workflows/bootstrap-seeds.yml",
                              "--source-ref", "refs/heads/master", "--source-digest",
                              release["revision"], "--deny-self-hosted-runners"]
            )
            self.assertEqual(calls, list(responses)[:3])

        args.archive = args.manifest = None
        with patch.object(seed, "urlopen", side_effect=download), patch.object(
                subprocess,
                "run",
                side_effect=verify
        ):
            seed.fetch(args)
            with self.assertRaisesRegex(ValueError, "already exists"):
                seed.fetch(args)
        self.assertEqual(calls, list(responses))
        self.smoke.assert_called_once()
        self.assertTrue((self.dest / seed.COMPILER).is_file())

    @patch.dict(os.environ, clear=True)
    def test_missing_release_or_manifest_stops_fetch(self):
        args, _ = self.release()
        args.archive = args.manifest = None
        for code, manifest in ((404, False), (403, False), (404, True)):
            responses = [BytesIO(b'{"tag_name":"test-release"}')] if manifest else []
            responses.append(
                self.enterContext(
                    HTTPError(seed.LATEST, code, "unavailable", {}, BytesIO())
                )
            )
            with self.subTest(code=code, manifest=manifest), patch.object(
                    seed,
                    "urlopen",
                    side_effect=responses
            ) as download:
                with self.assertRaises(HTTPError) as error:
                    seed.fetch(args)
                self.assertEqual(error.exception.code, code)
                self.assertEqual(download.call_count, len(responses))
                self.assertIsNone(
                    download.call_args_list[0].args[0].get_header("Authorization")
                )
                self.assertFalse(self.dest.exists())
        self.smoke.assert_not_called()

    def test_bad_attestation_or_tag_stops_before_asset_download(self):
        args, release = self.release()
        args.archive = args.manifest = None
        for tag, error in (("wrong", "invalid manifest"),
                           ("test-release", "attestation")):
            responses = [BytesIO(json.dumps(dict(tag_name=tag)).encode()),
                         BytesIO(json.dumps(release).encode()),
                         BytesIO(b"bundle")]
            with self.subTest(tag=tag), patch.object(
                    seed,
                    "urlopen",
                    side_effect=responses
            ) as download, \
                    patch.object(
                        subprocess,
                        "run",
                        side_effect=subprocess.CalledProcessError(1, "gh")
                    ), \
                    self.assertRaisesRegex(ValueError, error):
                seed.fetch(args)
            self.assertEqual(download.call_count, 3)
            self.assertFalse(self.dest.exists())
        self.smoke.assert_not_called()

    def test_unsupported_host_does_not_download(self):
        args, release = self.release()
        args.archive = args.manifest = None
        with patch.object(seed, "latest_release", return_value=release), patch.object(
                seed,
                "host",
                return_value="unknown"
        ), \
                patch.object(seed, "urlopen") as download:
            with self.assertRaisesRegex(ValueError, "no seed"):
                seed.fetch(args)
        download.assert_not_called()
        self.smoke.assert_not_called()

    def test_release_checks_both_hashes_and_revision_before_execution(self):
        args, release = self.release()
        pin = release["hosts"][seed.host()]
        for record, key, value, error in ((pin, "sha256", "0" * 64, "SHA-256 mismatch"),
                                          (pin, "seed_sha256", "0" * 64,
                                           "SHA-256 mismatch"),
                                          (release, "revision", "b" * 40,
                                           "does not match release revision"),
                                          (release, "revision", "",
                                           "invalid release revision"),
                                          (pin, "seed", "other.zip",
                                           "unexpected release asset")):
            with self.subTest(key=key, value=value), patch.dict(record, {key: value}):
                args.manifest.write_text(json.dumps(release))
                with self.assertRaisesRegex(ValueError, error):
                    seed.fetch(args)
                self.assertFalse(self.dest.exists())
        self.smoke.assert_not_called()

    def test_manifest_requires_one_matching_archive_for_each_host(self):
        hosts = {}
        index = SimpleNamespace(tag="test-release", directory=self.root)
        for key in ("linux-x86_64", "linux-aarch64", "darwin-aarch64", "win32-x86_64"):
            with patch.dict(self.metadata, host=key):
                args, release = self.release()
                hosts.update(release["hosts"])
        args.manifest.unlink()
        with patch.object(
                seed,
                "output",
                return_value="b" * 40
        ), self.assertRaisesRegex(ValueError, "wrong revision"):
            seed.manifest(index)
        self.assertFalse(args.manifest.exists())
        seed.manifest(index)
        self.assertEqual(
            json.loads(args.manifest.read_bytes()),
            dict(release, hosts=hosts)
        )
        duplicate = self.root / "bootstrap-seed-duplicate.zip"
        duplicate.write_bytes(args.archive.read_bytes())
        with self.assertRaisesRegex(ValueError, "duplicate"):
            seed.manifest(index)
        duplicate.unlink()
        args.archive.unlink()
        with self.assertRaisesRegex(ValueError, "all four"):
            seed.manifest(index)

    def test_manifest_rejects_unsafe_tag_and_bad_sidecar(self):
        args, release = self.release()
        index = SimpleNamespace(tag="../other", directory=self.root)
        with self.assertRaisesRegex(ValueError, "invalid seed release tag"):
            seed.manifest(index)
        name = release["hosts"][seed.host()]["seed"]
        with zipfile.ZipFile(args.archive, "w") as outer:
            outer.write(self.root / name, name)
            outer.writestr(name + ".sha256", f"{'0' * 64}  {name}\n")
        index.tag = "test-release"
        with self.assertRaisesRegex(ValueError, "checksum mismatch"):
            seed.manifest(index)

    def test_manifest_rejects_old_compilers(self):
        with patch.dict(self.metadata, version="Cloth Compiler v0.1.5"):
            self.release()
        with self.assertRaisesRegex(ValueError, r"cloth-0\.1\.6"):
            seed.manifest(SimpleNamespace(tag="test-release", directory=self.root))

    def test_manifest_rejects_mixed_toolchains(self):
        for field in ("llvm", "clang"):
            with self.subTest(field=field), patch.dict(self.metadata, {field: "23.1.7"}):
                self.release()
                with self.assertRaisesRegex(ValueError, "expected both"):
                    seed.manifest(SimpleNamespace(tag="test-release", directory=self.root))

    def test_offline_fetch_requires_both_inputs(self):
        args, _ = self.release()
        with patch.object(seed, "urlopen") as download:
            for missing, message in (("manifest", "--archive requires --manifest"),
                                     ("archive", "--manifest requires --archive")):
                with self.subTest(missing=missing), patch.object(args, missing, None), \
                        self.assertRaisesRegex(ValueError, message):
                    seed.fetch(args)
        download.assert_not_called()
        self.smoke.assert_not_called()
        self.assertFalse(self.dest.exists())

    def test_offline_install_and_update_preserve_working_seed_on_failure(self):
        args, _ = self.release()
        with patch.object(seed, "urlopen") as download, patch.object(
                subprocess,
                "run"
        ) as external:
            seed.fetch(args)
            args.update = True
            seed.fetch(args)
        download.assert_not_called()
        external.assert_not_called()
        self.smoke.assert_called_once()
        self.assertTrue((self.dest / "release.sha256").is_file())
        original = (self.dest / "seed.json").read_bytes()
        with patch.dict(self.metadata, revision="b" * 40):
            new, release = self.release()
        new.update = True
        self.smoke.side_effect = ValueError("smoke failed")
        with self.assertRaisesRegex(ValueError, "smoke failed"):
            seed.fetch(new)
        self.assertEqual((self.dest / "seed.json").read_bytes(), original)
        self.smoke.side_effect = None
        seed.fetch(new)
        self.assertEqual(
            json.loads((self.dest / "seed.json").read_bytes())["revision"],
            release["revision"]
        )
        backup, = self.root.glob("previous-seed-*/installed seed/seed.json")
        self.assertEqual(backup.read_bytes(), original)

    def test_failed_update_rename_restores_previous_seed(self):
        args, _ = self.release()
        seed.fetch(args)
        original = (self.dest / "seed.json").read_bytes()
        with patch.dict(self.metadata, revision="b" * 40):
            new, _ = self.release()
        new.update = True
        rename = Path.rename

        def fail_publish(source, target):
            if source.name == "seed" and target == self.dest:
                raise OSError("failed to move new seed")
            return rename(source, target)

        with patch.object(Path, "rename", fail_publish), self.assertRaisesRegex(
                OSError,
                "failed to move"
        ):
            seed.fetch(new)
        self.assertEqual((self.dest / "seed.json").read_bytes(), original)
        self.assertTrue((self.dest / seed.COMPILER).is_file())

    def test_update_preserves_unmarked_install_even_at_same_revision(self):
        seed.install(self.pack())
        original = (self.dest / "seed.json").read_bytes()
        args, _ = self.release()
        args.update = True
        with self.assertRaisesRegex(ValueError, "locally installed"):
            seed.fetch(args)
        self.assertEqual((self.dest / "seed.json").read_bytes(), original)
        self.assertFalse((self.dest / "release.sha256").exists())
        self.smoke.assert_called_once()

    def test_seed_version_floor(self):
        for version in ("0.1.6", "0.1.6+local.3", "0.1.10", "0.2.0", "1.0.0"):
            with self.subTest(version=version):
                seed.require_seed_version(f"Cloth Compiler v{version}")
        for version in ("0.0.99", "0.1.5", "0.1.5+local.3", "0.1.6-rc.1", "0.1", "unknown"):
            with self.subTest(version=version), self.assertRaisesRegex(
                    ValueError,
                    r"cloth-0\.1\.6.*make seed"
            ):
                seed.require_seed_version(f"Cloth Compiler v{version}")

    def test_old_starter_stops_before_building(self):
        previous = self.root / "old compiler"
        previous.write_bytes(b"previous")
        args = SimpleNamespace(
            shuttle="shuttle",
            output=self.dest,
            runtime=self.stage / self.runtime,
            single_stage=True
        )
        with patch.object(seed, "SEED", self.stage), patch.object(
                seed,
                "build"
        ) as build, \
                patch.dict(self.metadata, version="Cloth Compiler v0.1.5"):
            for action, compiler in ((seed.rebuild, None), (seed.rebuild, previous),
                                     (seed.package, None), (seed.package, previous),
                                     (seed.verify, None)):
                with self.subTest(action=action.__name__, compiler=compiler):
                    args.compiler = compiler
                    self.output.reset_mock()
                    with self.assertRaisesRegex(
                            ValueError,
                            r"cloth-0\.1\.6.*0\.1\.5.*make seed"
                    ):
                        action(args)
                    self.output.assert_called_once_with(
                        compiler or self.stage / seed.COMPILER,
                        "--version"
                    )
        build.assert_not_called()
        self.assertFalse(self.dest.exists())
        self.assertEqual(previous.read_bytes(), b"previous")

    def test_failed_version_query_reports_how_to_update(self):
        self.output.side_effect = subprocess.CalledProcessError(
            1,
            "Bootstrap --version"
        )
        with self.assertRaisesRegex(ValueError, "make seed"):
            seed.seed_target(self.stage / seed.COMPILER)

    def test_cached_old_seed_can_still_be_upgraded(self):
        with patch.dict(self.metadata, version="Cloth Compiler v0.1.5"):
            old, release = self.release()
            self.dest.mkdir()
            (self.dest / seed.COMPILER).write_bytes(b"old compiler")
            (self.dest / "seed.json").write_text(json.dumps(self.metadata))
            (self.dest / "release.sha256").write_text(
                release["hosts"][seed.host()]["seed_sha256"]
            )
        old.update = True
        with self.assertRaisesRegex(ValueError, r"cloth-0\.1\.6"):
            seed.fetch(old)
        with patch.dict(self.metadata, revision="b" * 40):
            new, _ = self.release()
        new.update = True
        seed.fetch(new)
        self.assertEqual(
            json.loads((self.dest / "seed.json").read_bytes())["version"],
            self.metadata["version"]
        )
        self.smoke.assert_called_once()

    def test_old_archive_cannot_replace_a_working_seed(self):
        args, _ = self.release()
        seed.fetch(args)
        original = (self.dest / "seed.json").read_bytes()
        with patch.dict(
                self.metadata,
                version="Cloth Compiler v0.1.5",
                revision="b" * 40
        ):
            old, _ = self.release()
        old.update = True
        self.smoke.reset_mock()
        with self.assertRaisesRegex(ValueError, r"cloth-0\.1\.6"):
            seed.fetch(old)
        self.smoke.assert_not_called()
        self.assertEqual((self.dest / "seed.json").read_bytes(), original)

    def test_build_uses_project_sources_and_relative_diagnostic_paths(self):
        target = self.metadata["target"]
        starter = self.root / "stage 1" / seed.COMPILER
        output_dir = self.root / "stage output"
        built = output_dir / target / seed.DRIVER
        library = self.stage / seed.STDLIB
        runtime = self.stage / "lib/cloth"
        common = ("shuttle", "build", "--manifest-path", seed.PROJECT, "--cc",
                  seed.LINKER, "--output-dir", output_dir)
        extra = ("--stdlib", library, "--runtime-dir", runtime)
        for compiler, paths in ((None, extra), (starter, ("--compiler", starter))):
            responses = ["sdk/include", "sdk", str(built)]
            with self.subTest(compiler=compiler), patch.object(
                    seed,
                    "output",
                    side_effect=responses
            ) as output:
                if compiler:
                    result = seed.build("shuttle", compiler, target, output_dir=output_dir)
                    bundled = compiler.parent / seed.STDLIB
                else:
                    result = seed.build("shuttle", None, target, library, runtime, output_dir=output_dir)
                    bundled = library
                self.assertEqual(result, built)
                invocation = output.call_args_list[2]
                self.assertEqual(invocation.args, common + paths)
                env = invocation.kwargs["env"]
                self.assertEqual(env["CLOTH_BOOTSTRAP_TARGET"], target)
                self.assertEqual(
                    env["CLOTH_BOOTSTRAP_SOURCE_PREFIX"],
                    str(seed.ROOT) + os.sep
                )
                self.assertEqual(
                    env["CLOTH_BOOTSTRAP_STDLIB_PREFIX"],
                    str(bundled.resolve()) + os.sep
                )

    def test_single_stage_builds_once_and_leaves_seed_untouched(self):
        built = self.root / "first"
        built.write_bytes(b"new compiler")
        command = ["seed.py", "rebuild", "--single-stage", "--runtime",
                   str(self.stage / self.runtime),
                   "--output", str(self.dest)]
        with patch.object(sys, "argv", command), patch.object(
                seed, "SEED",
                self.stage
        ), \
                patch.object(seed, "build", return_value=built) as build:
            seed.main()
        build.assert_called_once_with(
            "shuttle", None, self.metadata["target"],
            self.dest / seed.STDLIB, self.dest / "lib/cloth", output_dir=ANY
        )
        self.assertEqual((self.dest / seed.DRIVER).read_bytes(), built.read_bytes())
        self.assertEqual(
            (self.stage / seed.COMPILER).read_bytes(),
            seed.COMPILER.encode()
        )

    def test_selfhost_uses_previous_driver_and_publishes_only_on_success(self):
        previous = self.dest / seed.DRIVER
        self.dest.mkdir()
        previous.write_bytes(b"previous")
        built = self.root / "rebuilt"
        built.write_bytes(b"new compiler")
        command = ["seed.py", "rebuild", "--single-stage", "--compiler", str(previous),
                   "--runtime", str(self.stage / self.runtime), "--output",
                   str(self.dest)]
        with patch.object(sys, "argv", command), patch.object(
                seed,
                "SEED",
                self.root / "missing"
        ), \
                patch.object(
                    seed,
                    "build",
                    side_effect=[ValueError("build failed"), built]
                ) as build:
            with redirect_stderr(StringIO()) as error, self.assertRaises(SystemExit):
                seed.main()
            self.assertIn("build failed", error.getvalue())
            self.assertEqual(previous.read_bytes(), b"previous")
            seed.main()
        self.assertEqual(build.call_count, 2)
        self.output.assert_any_call(previous, "--print-target")
        build.assert_called_with(
            "shuttle", previous, self.metadata["target"], self.dest / seed.STDLIB,
            self.dest / "lib/cloth", output_dir=ANY
        )
        self.assertEqual(previous.read_bytes(), built.read_bytes())

    def test_rebuild_uses_current_libraries_and_compares_new_stages(self):
        archive = self.root / "current.a"
        archive.write_bytes(b"updated runtime")
        args = SimpleNamespace(
            compiler=None,
            shuttle="shuttle",
            output=self.dest,
            runtime=archive,
            single_stage=False
        )
        built = self.root / "built"
        built.write_bytes(b"new compiler")
        with patch.object(seed, "SEED", self.stage), patch.object(
                seed,
                "build",
                return_value=built
        ) as build:
            seed.rebuild(args)
        first, second = build.call_args_list
        self.assertEqual(
            first.args, ("shuttle", None, self.metadata["target"],
                         self.dest / seed.STDLIB, self.dest / "lib/cloth")
        )
        self.assertEqual(second.args[1].parent, self.dest)
        self.assertFalse(second.args[1].exists())
        self.assertEqual((self.dest / self.runtime).read_bytes(), archive.read_bytes())
        self.assertEqual((self.dest / seed.DRIVER).read_bytes(), built.read_bytes())
        self.assertEqual(
            (self.stage / seed.COMPILER).read_bytes(),
            seed.COMPILER.encode()
        )

    def test_codegen_change_installs_the_reproduced_stage(self):
        self.dest.mkdir()
        built = self.root / "shuttle-output"
        starters = []
        executables = []

        def build(shuttle, compiler, target, *libraries, output_dir):
            starters.append(compiler.read_bytes() if compiler else None)
            if compiler:
                self.assertEqual(compiler.parent, self.dest)
                executables.append(compiler.stat())
            built.write_bytes(b"new" if compiler else b"old")
            return built

        with patch.object(seed, "build", side_effect=build):
            seed.build_stages("shuttle", None, self.metadata["target"], self.dest)
        self.assertEqual(starters, [None, b"old", b"new"])
        # Overwriting a signed executable in place can invalidate its cached signature on macOS.
        first, second = executables
        self.assertFalse(os.path.samestat(first, second))
        installed = self.dest / seed.COMPILER
        self.assertTrue(os.path.samestat(second, installed.stat()))
        self.assertEqual(installed.read_bytes(), b"new")
        self.assertEqual(list(self.dest.iterdir()), [installed])

    def test_concurrent_publication_cannot_hide_a_divergent_third_stage(self):
        self.dest.mkdir()
        previous = self.dest / seed.DRIVER
        previous.write_bytes(b"previous")
        target = self.metadata["target"]
        shared = self.root / "build" / target / seed.DRIVER
        shared.parent.mkdir(parents=True)
        results = iter((b"first", b"second", b"third"))
        outputs = []

        def publish(tool, *args, **kwargs):
            if tool != "shuttle":
                return self.tool_output(tool, *args)
            built = shared
            if "--output-dir" in args:
                directory = Path(args[args.index("--output-dir") + 1])
                built = directory / target / seed.DRIVER
                built.parent.mkdir(parents=True, exist_ok=True)
            built.write_bytes(next(results))
            outputs.append(built)
            if len(outputs) == 3:
                # A second Shuttle publishes stage 2 again after the first
                # releases its lock, before Python can open the result.
                other = self.root / "other"
                other.write_bytes(b"second")
                other.replace(shared)
            return str(built)

        self.output.side_effect = publish
        with self.assertRaisesRegex(ValueError, "stage 2 and stage 3 executables differ"):
            seed.build_stages("shuttle", None, target, self.dest, name=seed.DRIVER)
        self.assertEqual(shared.read_bytes(), b"second")
        self.assertEqual(previous.read_bytes(), b"previous")
        self.assertEqual(len(set(outputs)), 3)
        self.assertFalse(any(path.exists() for path in outputs))
        self.assertEqual(list(self.dest.iterdir()), [previous])

    def test_shuttle_must_return_the_private_output(self):
        self.dest.mkdir()
        shared = self.root / "build" / self.metadata["target"] / seed.DRIVER
        shared.parent.mkdir(parents=True)
        shared.write_bytes(b"other build")
        self.output.side_effect = ["sdk/include", "sdk", str(shared)]
        with self.assertRaisesRegex(ValueError, "outside the stage output directory"):
            seed.build_stages("shuttle", None, self.metadata["target"], self.dest, single_stage=True)
        self.assertEqual(shared.read_bytes(), b"other build")
        self.assertEqual(list(self.dest.iterdir()), [])

    def test_replacing_shuttle_output_after_hash_cannot_change_stage_3_input(self):
        self.dest.mkdir()
        previous = self.dest / seed.DRIVER
        previous.write_bytes(b"previous")
        built = self.root / "shuttle-output"
        replacement = self.root / "replacement"
        replacement.write_bytes(b"third")
        results = iter((b"first", b"second", b"third"))
        starters = []
        digest = seed.digest

        def build(shuttle, compiler, target, *libraries, output_dir):
            starters.append(compiler.read_bytes() if compiler else None)
            built.write_bytes(next(results))
            return built

        def republish_after_hash(path):
            checksum = digest(path)
            # Another build publishes a different compiler at Shuttle's shared path.
            if path.read_bytes() == b"second" and replacement.exists():
                replacement.replace(built)
            return checksum

        with patch.object(seed, "build", side_effect=build), \
                patch.object(seed, "digest", side_effect=republish_after_hash):
            with self.assertRaisesRegex(ValueError, "stage 2 and stage 3 executables differ"):
                seed.build_stages("shuttle", None, self.metadata["target"], self.dest, name=seed.DRIVER)
        self.assertFalse(replacement.exists())
        self.assertEqual(starters, [None, b"first", b"second"])
        self.assertEqual(previous.read_bytes(), b"previous")
        self.assertEqual(list(self.dest.iterdir()), [previous])

    def test_changed_stage_cannot_verify_itself(self):
        self.dest.mkdir()
        built = self.root / "shuttle-output"

        def build(shuttle, compiler, target, *libraries, output_dir):
            if compiler:
                compiler.write_bytes(b"changed")
            built.write_bytes(b"changed" if compiler else b"first")
            return built

        with patch.object(seed, "build", side_effect=build):
            with self.assertRaisesRegex(ValueError, "stage 1 executable changed"):
                seed.build_stages("shuttle", None, self.metadata["target"], self.dest)
        self.assertEqual(list(self.dest.iterdir()), [])

    def test_verify_compares_the_executable_it_checked_for_target(self):
        installed = self.stage / seed.COMPILER
        built = self.root / "shuttle-output"
        built.write_bytes(b"different")

        def probe(compiler, *args):
            if compiler != installed and args == ("--print-target",):
                self.assertEqual(args, ("--print-target",))
                self.assertEqual(compiler.read_bytes(), b"different")
                built.write_bytes(installed.read_bytes())
            return self.tool_output(compiler, *args)

        self.output.side_effect = probe
        with patch.object(seed, "SEED", self.stage), patch.object(seed, "build", return_value=built):
            with self.assertRaisesRegex(ValueError, "installed seed and rebuild differ"):
                seed.verify(SimpleNamespace(shuttle="shuttle"))
        self.assertEqual(built.read_bytes(), installed.read_bytes())

    def test_wrong_target_discards_the_staged_compiler(self):
        self.dest.mkdir()
        with patch.object(seed, "build", return_value=self.stage / seed.COMPILER):
            with self.assertRaisesRegex(ValueError, "rebuilt compiler does not target other-target"):
                seed.build_stages("shuttle", None, "other-target", self.dest, single_stage=True)
        self.assertEqual(list(self.dest.iterdir()), [])

    def test_rebuild_preserves_installed_seed_and_previous_compiler(self):
        previous = self.dest / seed.DRIVER
        self.dest.mkdir()
        previous.write_bytes(b"previous")
        starter = self.stage / seed.COMPILER
        args = SimpleNamespace(
            compiler=None,
            shuttle="shuttle",
            output=self.stage,
            runtime=self.stage / self.runtime,
            single_stage=False
        )
        with patch.object(seed, "SEED", self.stage), \
                patch.object(seed, "build", side_effect=[starter, previous, starter]) as build:
            with self.assertRaisesRegex(ValueError, "separate"):
                seed.rebuild(args)
            build.assert_not_called()
            args.output = self.dest
            with self.assertRaisesRegex(ValueError, "stage 2 and stage 3 executables differ"):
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
        for field, value, error in (("host", "another-host", "this host"),
                                    ("llvm", "19.1", "requires LLVM"),
                                    ("llvm", "23.1.7", "requires LLVM"),
                                    ("clang", "23.1.7", "expected both")):
            with self.subTest(field=field), patch.dict(self.metadata, {field: value}):
                with self.assertRaisesRegex(ValueError, error):
                    seed.install(self.pack())
        self.smoke.assert_not_called()
        self.assertFalse(self.dest.exists())

    def test_wrong_sdk_stops_before_installation(self):
        for versions, message in ((["23.1.7"], "expected LLVM"),
                                  ([seed.LLVM_VERSION, "Apple clang version 17.0.0"], "expected Clang")):
            with self.subTest(versions=versions), patch.object(seed, "output", side_effect=versions):
                with self.assertRaisesRegex(ValueError, message):
                    seed.install(self.pack())
        self.smoke.assert_not_called()
        self.assertFalse(self.dest.exists())

    @patch.dict(os.environ, CLOTH_CLANG="current", CLOTH_SEED_CLANG="previous")
    def test_previous_seed_uses_its_clang_for_stage_one_only(self):
        self.metadata.pop("clang")
        self.metadata.update(version="Cloth Compiler v0.1.6", llvm="18.1.3")
        (self.stage / "seed.json").write_text(json.dumps(self.metadata))
        target = self.metadata["target"]
        built = self.root / target / seed.DRIVER
        with patch.object(seed, "SEED", self.stage), patch.object(sys, "platform", "linux"):
            self.output.side_effect = ["Ubuntu clang version 18.1.3 (1)", "sdk/include", "sdk", str(built),
                                       "sdk/include", "sdk", str(built)]
            seed.build("shuttle", None, target, output_dir=self.root)
            seed.build("shuttle", built, target, output_dir=self.root)
            stages = [call.kwargs["env"] for call in self.output.call_args_list if call.args[0] == "shuttle"]
            self.assertEqual([env["CLOTH_CLANG"] for env in stages], ["previous", "current"])
            self.assertEqual(stages[0]["C_INCLUDE_PATH"], stages[1]["C_INCLUDE_PATH"])
            self.assertEqual(os.environ["CLOTH_CLANG"], "current")

    @patch.dict(os.environ, CLOTH_SEED_CLANG="previous")
    def test_previous_sdk_exception_is_limited_to_the_old_seed(self):
        self.metadata.pop("clang")
        with patch.object(sys, "platform", "win32"):
            self.metadata.update(version="Cloth Compiler v0.1.6", llvm="22.1.8")
            self.output.return_value = "clang version 23.1.8"
            self.output.side_effect = None
            with self.assertRaisesRegex(ValueError, "expected Clang 22.1.8"):
                seed.seed_environment(self.metadata)
            self.metadata.update(version="Cloth Compiler v0.1.7")
            with self.assertRaisesRegex(ValueError, "expected both"):
                seed.seed_environment(self.metadata)

    @patch.dict(os.environ, CLOTH_SEED_CLANG="previous", CLOTH_CLANG="current")
    def test_previous_release_needs_its_host_driver(self):
        self.metadata.pop("clang")
        self.metadata["version"] = "Cloth Compiler v0.1.6"
        for platform, version in (("linux", "18.1.3"), ("darwin", "18.1.8"), ("win32", "22.1.8")):
            with self.subTest(platform=platform), patch.object(sys, "platform", platform):
                self.metadata["llvm"] = version
                with patch.dict(os.environ, CLOTH_SEED_CLANG=""), self.assertRaisesRegex(
                        ValueError, "CLOTH_SEED_CLANG"):
                    seed.seed_environment(self.metadata)
                self.output.side_effect = [f"clang version {version}", "sdk/include"]
                self.assertEqual(seed.seed_environment(self.metadata)["CLOTH_CLANG"], "previous")
        self.metadata["llvm"] = seed.LLVM_VERSION
        self.assertEqual(seed.seed_environment(self.metadata)["CLOTH_CLANG"], "current")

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
        for name, error in ((seed.COMPILER, "checksum mismatch"),
                            ("../outside", "unexpected seed path")):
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

        def package_output(tool, *args):
            if tool == starter and args == ("--version",):
                return self.metadata["version"] + "+starter"
            return self.tool_output(tool, *args)

        self.output.side_effect = package_output
        current = self.root / "runtime.a"
        current.write_bytes(b"current runtime")
        rebuilt = self.root / "new compiler"
        rebuilt.write_bytes(b"rebuilt compiler")
        args = SimpleNamespace(
            compiler=None,
            output=self.root,
            shuttle="shuttle",
            runtime=current
        )
        with patch.object(seed, "SEED", self.stage), patch.object(
                seed,
                "build",
                return_value=rebuilt
        ) as build:
            seed.package(args)
        self.assertEqual(build.call_count, 2)
        self.assertIsNone(build.call_args_list[0].args[1])
        self.assertNotEqual(build.call_args_list[1].args[1], starter)
        self.assertEqual(starter.read_bytes(), seed.COMPILER.encode())
        archive, = self.root.glob("*.zip")
        self.assertIn(f"-llvm{seed.LLVM_VERSION}-", archive.name)
        with zipfile.ZipFile(archive) as bundle:
            metadata = json.loads(bundle.read("seed.json"))
            self.assertEqual(metadata["version"], self.metadata["version"])
            self.assertEqual(metadata["llvm"], seed.LLVM_VERSION)
            self.assertEqual(metadata["clang"], seed.LLVM_VERSION)
            self.assertEqual(bundle.read(seed.COMPILER), rebuilt.read_bytes())
            self.assertEqual(bundle.read(self.runtime), current.read_bytes())
            library = seed.PROJECT / "Stdlib/StandardLibrary/src/Library.co"
            self.assertEqual(
                bundle.read(f"{seed.STDLIB}/Library.co"),
                library.read_bytes()
            )
            self.assertTrue(set(seed.LICENSES).issubset(bundle.namelist()))

    def test_different_stages_do_not_produce_an_archive(self):
        first = self.stage / seed.COMPILER
        second = self.root / "second"
        second.write_bytes(b"different")
        args = SimpleNamespace(
            compiler=first,
            output=self.root,
            shuttle="shuttle",
            runtime=self.stage / self.runtime
        )
        third = self.root / "third"
        third.write_bytes(b"still different")
        with patch.object(seed, "build", side_effect=[first, second, third]):
            with self.assertRaisesRegex(ValueError, "stage 2 and stage 3 executables differ"):
                seed.package(args)
        self.assertEqual(list(self.root.glob("*.zip*")), [])


if __name__ == "__main__":
    unittest.main()
