# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Exercise release installation and staged rebuilds without network or a compiler."""

from contextlib import redirect_stderr, redirect_stdout
from io import BytesIO, StringIO
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch
from urllib.error import HTTPError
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
        asset = self.root / f"bootstrap-seed-{self.metadata['host']}.zip"
        with zipfile.ZipFile(asset, "w") as bundle:
            for path in (inner.archive, inner.archive.with_suffix(".zip.sha256")):
                bundle.write(path, path.name)
        pin = dict(asset=asset.name, sha256=seed.digest(asset),
                   seed=inner.archive.name, seed_sha256=inner.sha256)
        release = dict(tag="test-release", revision=self.metadata["revision"], hosts={self.metadata["host"]: pin})
        args = SimpleNamespace(archive=asset, manifest=self.root / "seeds.json", destination=self.dest, update=False)
        args.manifest.write_text(json.dumps(release))
        return args, release

    @patch.dict(os.environ, GITHUB_TOKEN="test-token")
    def test_download_latest_attested_host_once(self):
        args, release = self.release()
        calls = []
        base = "https://github.com/iso2t/Cloth/releases/download/test-release/"
        responses = {seed.LATEST: b'{"tag_name":"test-release"}', base + "seeds.json": args.manifest.read_bytes(),
                     base + "seeds.json.sigstore.json": b"bundle", base + args.archive.name: args.archive.read_bytes()}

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
            self.assertEqual(command[6:], ["--repo", "iso2t/Cloth", "--signer-workflow",
                                          "iso2t/Cloth/.github/workflows/bootstrap-seeds.yml",
                                          "--source-ref", "refs/heads/master", "--source-digest",
                                          release["revision"], "--deny-self-hosted-runners"])
            self.assertEqual(calls, list(responses)[:3])

        args.archive = args.manifest = None
        with patch.object(seed, "urlopen", side_effect=download), patch.object(subprocess, "run", side_effect=verify):
            seed.fetch(args)
            with self.assertRaisesRegex(ValueError, "already exists"):
                seed.fetch(args)
        self.assertEqual(calls, list(responses))
        self.smoke.assert_called_once()
        self.assertTrue((self.dest / seed.COMPILER).is_file())

    def test_only_no_full_release_uses_original_prerelease(self):
        original = json.loads(seed.LEGACY.read_bytes())
        missing = HTTPError(seed.LATEST, 404, "not found", {}, BytesIO())
        with patch.dict(os.environ, clear=True), patch.object(seed, "urlopen", side_effect=missing) as download:
            self.assertEqual(seed.latest_release(self.root), original)
            self.assertIsNone(download.call_args.args[0].get_header("Authorization"))
        for responses in ([HTTPError(seed.LATEST, 403, "forbidden", {}, BytesIO())],
                          [BytesIO(b'{"tag_name":"test-release"}'), missing]):
            with patch.object(seed, "urlopen", side_effect=responses), self.assertRaises(HTTPError):
                seed.latest_release(self.root)

    def test_bad_attestation_or_tag_stops_before_asset_download(self):
        args, release = self.release()
        args.archive = args.manifest = None
        for tag, error in (("wrong", "invalid manifest"), ("test-release", "attestation")):
            responses = [BytesIO(json.dumps(dict(tag_name=tag)).encode()), BytesIO(json.dumps(release).encode()),
                         BytesIO(b"bundle")]
            with self.subTest(tag=tag), patch.object(seed, "urlopen", side_effect=responses) as download, \
                    patch.object(subprocess, "run", side_effect=subprocess.CalledProcessError(1, "gh")), \
                    self.assertRaisesRegex(ValueError, error):
                seed.fetch(args)
            self.assertEqual(download.call_count, 3)
            self.assertFalse(self.dest.exists())
        self.smoke.assert_not_called()

    def test_unsupported_host_does_not_download(self):
        args, release = self.release()
        args.archive = args.manifest = None
        with patch.object(seed, "latest_release", return_value=release), patch.object(seed, "host", return_value="unknown"), \
                patch.object(seed, "urlopen") as download:
            with self.assertRaisesRegex(ValueError, "no seed"):
                seed.fetch(args)
        download.assert_not_called()
        self.smoke.assert_not_called()

    def test_release_checks_both_hashes_and_revision_before_execution(self):
        args, release = self.release()
        pin = release["hosts"][seed.host()]
        for record, key, error in ((pin, "sha256", "SHA-256 mismatch"),
                                   (pin, "seed_sha256", "SHA-256 mismatch"),
                                   (release, "revision", "release revision"),
                                   (pin, "seed", "unexpected release asset")):
            with self.subTest(key=key), patch.dict(record, {key: "0" * 64}):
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
        with self.assertRaisesRegex(ValueError, "wrong revision"):
            seed.manifest(index)
        self.assertFalse(args.manifest.exists())
        with patch.object(seed, "output", return_value=self.metadata["revision"]):
            seed.manifest(index)
            self.assertEqual(json.loads(args.manifest.read_bytes()), dict(release, hosts=hosts))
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

    def test_offline_install_and_update_preserve_working_seed_on_failure(self):
        args, _ = self.release()
        with patch.object(seed, "urlopen") as download:
            seed.fetch(args)
            args.update = True
            seed.fetch(args)
        download.assert_not_called()
        self.smoke.assert_called_once()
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
        self.assertEqual(json.loads((self.dest / "seed.json").read_bytes())["revision"], release["revision"])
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

        with patch.object(Path, "rename", fail_publish), self.assertRaisesRegex(OSError, "failed to move"):
            seed.fetch(new)
        self.assertEqual((self.dest / "seed.json").read_bytes(), original)
        self.assertTrue((self.dest / seed.COMPILER).is_file())

    def test_update_recognizes_legacy_install_but_preserves_local_install(self):
        seed.install(self.pack())
        with patch.dict(self.metadata, revision="c" * 40):
            args, _ = self.release()
        args.update = True
        with self.assertRaisesRegex(ValueError, "locally installed"):
            seed.fetch(args)
        legacy = self.root / "legacy.json"
        legacy.write_text(json.dumps(dict(tag="original", revision=self.metadata["revision"])))
        with patch.object(seed, "LEGACY", legacy):
            seed.fetch(args)
        self.assertTrue((self.dest / "release.sha256").is_file())
        args.archive = args.manifest = None
        missing = HTTPError(seed.LATEST, 404, "not found", {}, BytesIO())
        with patch.object(seed, "urlopen", side_effect=missing), self.assertRaisesRegex(ValueError, "original prerelease"):
            seed.fetch(args)

    def test_seed_comparisons_keep_grouping_and_literal_contents(self):
        source = r'''if (valid && node(id).kind == |(.Name,
            .Member)
    && text != &("a,b", "\"b\"")) return ch == |(',', ')');
// x == |(0, 1)
string example = "x == |(0, 1)";'''
        expected = r'''if (valid && (node(id).kind == Kind.Name || node(id).kind == Kind.Member)
    && (text != "a,b" && text != "\"b\"")) return (ch == ',' || ch == ')');
// x == |(0, 1)
string example = "x == |(0, 1)";'''
        self.assertEqual(seed.seed_source(source, {"Kind": {".Name", ".Member"}}), expected)
        self.assertEqual(seed.seed_source("size == &(a, b)", {}), "(size == a && size == b)")

    def test_seed_matches_keep_operators_literals_and_nested_arms(self):
        source = """x... {
            when A | B |flag && p(n | m)| = { f(); 10; };
            when |(.C, .D) = {1, 2};
            when _ = y... { when true = 1; when _ = 0; };
        };"""
        expected = """x... {
            A | B if (flag && p(n | m)) { f(); 10; }
            |(.C, .D) = {1, 2};
            else = y... { true = 1; else = 0; };
        };"""
        self.assertEqual(seed.seed_source(source, {}).split(), expected.split())

    def test_seed_matches_preserve_quantifiers_and_statement_blocks(self):
        source = """x... {
            when == |(1, 2) |y == |(3, 4)| = { if (ok) { f(); } };
            when 3 = { y... { when _ = {}; } };
            when 4 = { while (ready()) { f(); } };
            when _ = {};
        }"""
        expected = """x... {
            == |(1, 2) if ((y == 3 || y == 4)) { if (ok) { f(); } }
            3 { y... { else {} } }
            4 { while (ready()) { f(); } }
            else {}
        }"""
        self.assertEqual(seed.seed_source(source, {}).split(), expected.split())

    def test_seed_matches_ignore_comments_and_literal_text(self):
        source = '''// x... { when _ = 1; }
fn<string> example(int when) = "x... { when _ = 1; }";
/* x... { when _ = {}; } */'''
        self.assertEqual(seed.seed_source(source, {}), source)

    def test_seed_captures_subject_once_and_preserves_loop_jumps(self):
        source = """def type := program.expression(body, operands[i])... info {
            when _ |!info.fallsThrough| = break;
            when _ |skip, check(i, info)| = continue;
            when _ = info.first();
        };"""
        prefix = "def info := program.expression(body, operands[i]); def type := info... {"
        body = "{ if (!info.fallsThrough) { break; } else if ((skip) && (check(i, info))) { continue; } else { info.first(); } }"
        modern = prefix + " when _ = " + body + "; };"
        legacy = prefix + " else " + body + " };"
        self.assertEqual(seed.seed_source(source, {}, False).split(), modern.split())
        self.assertEqual(seed.seed_source(source, {}).split(), legacy.split())

    def test_seed_nullable_subject_and_guarded_fallback(self):
        source = """return lookup(id)... item {
            when null = return {0, 0};
            when _ |item.direct| = item.value;
            when _ = { read(item); };
        };
        mt<Binding?> lookup(NodeId id) = null;"""
        prefix = "Binding? item := lookup(id); return item... {"
        tail = "}; mt<Binding?> lookup(NodeId id) = null;"
        body = "{ if (item.direct) { item.value; } else { read(item); } }"
        modern = prefix + " when null = { return {0, 0}; }; when _ = " + body + "; " + tail
        legacy = prefix + " null { return {0, 0}; } else " + body + " " + tail
        self.assertEqual(seed.seed_source(source, {}, False).split(), modern.split())
        self.assertEqual(seed.seed_source(source, {}).split(), legacy.split())

    def test_seed_nullable_method_subject_keeps_self(self):
        source = """mt<usize?> indexOf(string text) = null;
        return self.indexOf(search)... at { when null = self; when _ = self.substring(0, at); };"""
        for legacy in (True, False):
            translated = seed.seed_source(source, {}, legacy)
            self.assertIn("usize? at := self.indexOf(search); return at...", translated)
            self.assertEqual(translated.count("self.indexOf(search)"), 1)

    def test_seed_direct_jumps_without_guards(self):
        source = "kind... { when .Next = continue; when .Done = break; when _ = return; }"
        modern = "kind... { when .Next = { continue; }; when .Done = { break; }; when _ = { return; }; }"
        legacy = "kind... { .Next { continue; } .Done { break; } else { return; } }"
        self.assertEqual(seed.seed_source(source, {}, False).split(), modern.split())
        self.assertEqual(seed.seed_source(source, {}).split(), legacy.split())

    def test_seed_assignment_and_guarded_jump_in_loop(self):
        source = """mt<Ownership?> owner(usize item) = null;
        while (ancestor != 0) {
            ancestor = owner(ancestor)... parent {
                when null = break;
                when _ = parent.list;
            };
            peek()... ch { when 0 = break; when _ = return false |!scan(ch)|; }
        }"""
        prefix = """mt<Ownership?> owner(usize item) = null;
        while (ancestor != 0) {
            Ownership? parent := owner(ancestor); ancestor = parent... {"""
        modern = prefix + """
                when null = { break; }; when _ = parent.list;
            };
            def ch := peek(); ch... { when 0 = { break; }; when _ = { if (!scan(ch)) return false; }; }
        }"""
        legacy = prefix + """
                null { break; } else = parent.list;
            };
            def ch := peek(); ch... { 0 { break; } else { if (!scan(ch)) return false; } }
        }"""
        self.assertEqual(seed.seed_source(source, {}, False).split(), modern.split())
        self.assertEqual(seed.seed_source(source, {}).split(), legacy.split())

    def test_seed_omits_contracts_but_translates_guards_in_the_body(self):
        source = """typedef<struct> Span |first <= past| {
            pub usize first, pub usize past;
            pub mt<usize> at(usize i)|i < past - first|= first + i;
        }
        final typedef<class> Buffer(usize handle) |handle != 0|;
        fn<int> read(int[] xs, usize i ?: 0)
            |xs::size != 0, i < xs::size || i == |(1, 2)| {
            return xs[i] |i < xs::size|;
            return 0;
        }
        fn<int> mask(int x) = x | 1; // fn f() |false| {}
        """
        expected = """typedef<struct> Span {
            pub usize first, pub usize past;
            pub mt<usize> at(usize i)= first + i;
        }
        final typedef<class> Buffer(usize handle) ;
        fn<int> read(int[] xs, usize i ?: 0) {
            if (i < xs::size) return xs[i];
            return 0;
        }
        fn<int> mask(int x) = x | 1; // fn f() |false| {}
        """
        for legacy in (False, True):
            self.assertEqual(seed.seed_source(source, {}, legacy).split(), expected.split())

    def test_seed_guards_keep_evaluation_order_and_nested_commas(self):
        source = """for (def item <- items) |ready(item, i), active || forced| {
            continue |skip(item)|;
            result += read(item, i) |valid(item), visible(item)|;
            break |done|;
        }
        while (more()) |next() == '*', peek() == '/'| finish();
        return null |missing || failed()|;"""
        expected = """for (def item <- items) if ((ready(item, i)) && (active || forced)) {
            if (skip(item)) continue;
            if ((valid(item)) && (visible(item))) result += read(item, i);
            if (done) break;
        }
        while (more()) if ((next() == '*') && (peek() == '/')) finish();
        if (missing || failed()) return null;"""
        for legacy in (False, True):
            self.assertEqual(seed.seed_source(source, {}, legacy), expected)

    def test_seed_guards_keep_comparison_groups_and_unrelated_pipes(self):
        source = """// return |done|;
        string text = "break |flag|;";
        bits |= left | right;
        for (def x <- xs) |x == |(1, 2)| return x;
        i++ |at(i, ',')|;"""
        expected = source.replace("|x == |(1, 2)|", "if (x == |(1, 2))").replace(
            "i++ |at(i, ',')|", "if (at(i, ',')) i++")
        self.assertEqual(seed.seed_source(source, {}, False), expected)
        self.assertEqual(seed.seed_source(source, {}), expected.replace("x == |(1, 2)", "(x == 1 || x == 2)"))

    def test_seed_suffix_guards_follow_bitwise_or_without_relying_on_spaces(self):
        source = """bits |= a | b |enabled|;
        return a|b| enabled, n == |(1, 2) |;"""
        expected = """if (enabled) bits |= a | b;
        if ((enabled) && (n == |(1, 2))) return a|b;"""
        self.assertEqual(seed.seed_source(source, {}, False), expected)
        match = "x... { when A | B| enabled | = 1; when _ = 0; };"
        self.assertEqual(seed.seed_source(match, {}).split(), "x... { A | B if (enabled) = 1; else = 0; };".split())

    def test_seed_guards_distinguish_returned_literals_from_prior_blocks(self):
        source = """if (ready) { start(); }
        return {{0, 0}, {0, 0}} |!active()|;
        return {a, b} |valid(a, b), complete|;"""
        expected = """if (ready) { start(); }
        if (!active()) return {{0, 0}, {0, 0}};
        if ((valid(a, b)) && (complete)) return {a, b};"""
        for legacy in (False, True):
            self.assertEqual(seed.seed_source(source, {}, legacy), expected)

    def test_seed_match_guard_lists_use_one_short_circuit_predicate(self):
        source = "x... { when |(.A, .B) |n > 0, check(xs[0], n) || force| = 1; when _ = 0; };"
        test = "(n > 0) && (check(xs[0], n) || force)"
        modern = "x... { when |(.A, .B) |" + test + "| = 1; when _ = 0; };"
        legacy = "x... { |(.A, .B) if (" + test + ") = 1; else = 0; };"
        self.assertEqual(seed.seed_source(source, {}, False), modern)
        self.assertEqual(seed.seed_source(source, {}).split(), legacy.split())

    def test_seed_does_not_duplicate_unknown_calls_or_partial_operands(self):
        for expression in ("ptr == &(x)", "next() == |(1, 2)", "a + b == |(1, 2)", "peek(i++) == |(1, 2)"):
            with self.subTest(expression=expression):
                self.assertEqual(seed.seed_source(expression, {}), expression)

    def test_seed_comparisons_require_unambiguous_cases(self):
        cases = {".Name", ".Member"}
        with self.assertRaisesRegex(ValueError, "qualify ambiguous"):
            seed.seed_source("kind == |(.Name, .Member)", {"Kind": cases, "Other": cases})

    def test_only_older_seeds_need_the_compatibility_driver(self):
        target = self.metadata["target"]
        library = self.stage / seed.STDLIB
        runtime = self.stage / "lib/cloth"
        bridge = self.root / "seed-driver"
        driver = self.root / "cloth"
        previous = self.root / "previous"
        fixture = library / "std/example.clib"
        source = "return value... { when _ = value != &(1, 2); };"
        fixture.write_text(source)
        collections = library / "std/collections.co"
        forwarding = 'fn<T> forward<T>(T value) = intrinsic "collections.forward";\nacquire(std::move(value));'
        imports = Path("Frontend/src/semantic/imports.co")
        collections.write_text(forwarding)
        paths = library / "std/paths.co"
        owned_search = (seed.PROJECT / "Stdlib/StandardLibrary/src/std/paths.co").read_text(encoding="utf-8")
        paths.write_text(owned_search, encoding="utf-8")
        primitive = library / "std/primitive.co"
        methods = """typedef<intrinsic "primitive.char"> Char {
            mt<self> mapCase(bool upper) = intrinsic "char.map_case";
            mt<self> toUpperCase() = mapCase(true);
            mt<self> toLowerCase() = self.mapCase(false);
            mt<bool> sameUpper(char other) = self.toUpperCase() == other.toUpperCase();
        }
        typedef<intrinsic "primitive.string"> String {
            mt<bool> example() = contains("mapCase(true)");
        }"""
        writer = (seed.PROJECT / "Stdlib/StandardLibrary/src/std/primitive.co").read_text(encoding="utf-8")
        bindings = {"numeric": "integer.format", "strings": "text.utf8.encode", "files": "io.file.read_text"}
        for module in bindings:
            path = Path("std") / f"{module}.co"
            (library / path).write_bytes((seed.PROJECT / "Stdlib/StandardLibrary/src" / path).read_bytes())
        for compiler, statuses, missing in (
                (None, [1, 1], "syntax"), (previous, [1, 1], "syntax"), (previous, [1, 0], "syntax"),
                (previous, [0, 0], "relative paths"), (previous, [0, 0], "locals"),
                (previous, [0, 0], "fields"), (previous, [0, 0], "aggregates"),
                (previous, [0, 0], "temporaries"), (previous, [0, 0], "value-only ABI"),
                (previous, [0, 0], "private bindings"), (previous, [0, 1], "directory search"),
                (previous, [1, 0, 0], "text writer"),
                (previous, [0, 0], "array result transfer"), (previous, [0, 0], None)):
            original = writer if missing == "text writer" else methods
            primitive.write_text(original, encoding="utf-8")
            needs_bridge = missing is not None
            builds = []

            codes = iter(statuses)

            def run(args, **kwargs):
                code = next(codes)
                if "--emit" not in args and "-P" not in args:
                    self.assertEqual(args[args.index("--src") + 1].read_text(), "using std::paths;")
                if code == 0 and "--emit" in args:
                    probe = args[args.index("--src") + 1]
                    selected = args[args.index("--stdlib") + 1]
                    if missing == "text writer":
                        self.assertNotEqual(selected, library)
                        self.assertNotIn('"string.writer.', (selected / "std/primitive.co").read_text(encoding="utf-8"))
                    else:
                        self.assertEqual(selected, library)
                    self.assertIn("using std::collections;", probe.read_text())
                    self.assertIn("ch.toUpperCase()", probe.read_text())
                    self.assertIn("Child? c", probe.read_text())
                    self.assertIn("items.append(std::move(c))", probe.read_text())
                    self.assertIn("data = makeArray()", probe.read_text())
                    self.assertIn("Local::new", probe.read_text())
                    self.assertIn("child = Child::new", probe.read_text())
                    self.assertIn("children = [Child::new]", probe.read_text())
                    self.assertIn("; Child::new;", probe.read_text())
                    self.assertIn("pub mt<usize> handle() = raw()", probe.read_text())
                    prefix = kwargs["env"]["CLOTH_BOOTSTRAP_SOURCE_PREFIX"]
                    self.assertEqual(prefix, str(probe.parent) + os.sep)
                    path = str(probe) if missing == "relative paths" else probe.name
                    ir = [f'c"{path}\\00"']
                    if missing != "locals":
                        ir.append("call void @cloth_rt_object_cleanup(ptr %1, i8 0)")
                        ir.append(f"call void @cloth_rt_object_cleanup(ptr %2, i8 {int(missing == 'temporaries')})")
                    if missing != "fields":
                        ir.append("call void @cloth_rt_object_field(i64 %1, ptr %2, i64 %3)")
                    if missing != "aggregates":
                        ir.append("call void @cloth_rt_object_members(ptr %1, ptr %2, i8 1, ptr null, i64 %3, i8 0)")
                    if missing == "value-only ABI":
                        ir.append("define void @cloth_heap_v1_50726f6265_74657374_626f6f6c_w0_r(")
                    if missing != "private bindings":
                        ir.append("define hidden i64 @cloth_private_v1_50726f6265_726177_r_7573697a65_w0()")
                    ir.append("call void @cloth_rt_array_assign(ptr %1, ptr %2, i64 0, i64 4, i64 4)")
                    ir.append("%3 = call { ptr, i64, i64, ptr } @cloth.makeArray()")
                    if missing == "array result transfer":
                        ir.append("call void @cloth_rt_array_assign(ptr %1, ptr %2, i64 1, i64 4, i64 4)")
                    ir.append("}")
                    args[args.index("-o") + 1].write_text("\n".join(ir))
                return subprocess.CompletedProcess(args, code)

            def output(*args, **kwargs):
                if args[0] == seed.LLVM_CONFIG:
                    return str(self.root)
                if args[1] == "--print-target":
                    return target
                builds.append(args)
                project = args[args.index("--manifest-path") + 1]
                sources = args[args.index("--stdlib") + 1]
                self.assertEqual(kwargs["env"]["CLOTH_BOOTSTRAP_SOURCE_PREFIX"], str(project.parent) + os.sep)
                self.assertEqual(kwargs["env"]["CLOTH_BOOTSTRAP_STDLIB_PREFIX"], str(sources) + os.sep)
                if args[2] == "seed-driver":
                    if missing == "text writer":
                        self.assertEqual(project, seed.PROJECT)
                        self.assertEqual((sources / "std/paths.co").read_text(encoding="utf-8"), owned_search)
                        self.assertEqual((sources / "std/collections.co").read_text(), forwarding)
                        adapted = (sources / "std/primitive.co").read_text(encoding="utf-8")
                        self.assertIn('intrinsic "string.encode_chars"', adapted)
                        self.assertIn('split(separator::str)', adapted)
                        self.assertEqual(adapted.split("pub mt<self> replace(", 1)[1], writer.split("pub mt<self> replace(", 1)[1])
                        for module, binding in bindings.items():
                            path = Path("std") / f"{module}.co"
                            self.assertNotIn(binding, (sources / path).read_text(encoding="utf-8"))
                            self.assertIn(binding, (library / path).read_text(encoding="utf-8"))
                        return str(bridge)
                    if missing == "array result transfer":
                        self.assertEqual(project, seed.PROJECT)
                        self.assertEqual(sources, library)
                        return str(bridge)
                    if missing != "private bindings":
                        adapted = (sources / "std/paths.co").read_text(encoding="utf-8")
                        self.assertIn('= intrinsic "io.path.read_directory";', adapted)
                        self.assertNotIn("DirectorySearch", adapted)
                        self.assertNotIn("io.directory.", adapted)
                        self.assertNotIn("std::move", adapted)
                        self.assertNotIn("using std::memory;", adapted)
                    if missing == "directory search":
                        self.assertEqual(project, seed.PROJECT)
                        self.assertEqual((sources / "std/collections.co").read_text(), forwarding)
                        return str(bridge)
                    self.assertNotEqual(project, seed.PROJECT)
                    self.assertTrue((project / "Frontend/src/seed_driver.co").is_file())
                    support = Path("Support/src/api.co")
                    for helper in ("fn<usize> createNativeBuffer", "fn releaseNativeBuffer", "fn<usize> reserveStorage"):
                        self.assertIn("pub " + helper, (project / support).read_text())
                        self.assertNotIn("pub " + helper, (seed.PROJECT / support).read_text())
                    if missing == "private bindings":
                        self.assertEqual(sources, library)
                        self.assertEqual((project / imports).read_text(), (seed.PROJECT / imports).read_text())
                        return str(bridge)
                    legacy = "return value... { else = (value != 1 && value != 2); };"
                    self.assertEqual((sources / "std/example.clib").read_text(), legacy if statuses[1] else source)
                    qualified = methods.replace("= mapCase(true)", "= self.mapCase(true)")
                    self.assertEqual((sources / "std/primitive.co").read_text(), qualified)
                    self.assertEqual((sources / "std/collections.co").read_text(),
                                     "fn<T> forward<T>(T value) = value;\nacquire(value);")
                    for local in ("unit", "source"):
                        self.assertIn(f"table.imports.append({local})", (project / imports).read_text())
                        self.assertIn(f"table.imports.append(std::move({local}))", (seed.PROJECT / imports).read_text())
                    return str(bridge)
                self.assertEqual(project, seed.PROJECT)
                self.assertEqual(sources, library)
                self.assertEqual(fixture.read_text(), source)
                self.assertEqual(primitive.read_text(encoding="utf-8"), original)
                self.assertEqual(collections.read_text(), forwarding)
                self.assertEqual(paths.read_text(encoding="utf-8"), owned_search)
                return str(driver)

            with self.subTest(compiler=compiler, missing=missing), patch.object(seed, "output", side_effect=output), \
                    patch.object(subprocess, "run", side_effect=run) as probe:
                self.assertEqual(seed.build("shuttle", compiler, target, library, runtime), driver)
                self.assertEqual(probe.call_count, len(statuses))
                self.assertEqual(probe.call_args.args[0][0], compiler or seed.SEED / seed.COMPILER)
                self.assertEqual(len(builds), 1 + needs_bridge)
                if needs_bridge:
                    self.assertEqual(builds[0][2], "seed-driver")
                    self.assertIn(compiler or seed.SEED / seed.COMPILER, builds[0])
                    if missing not in ("array result transfer", "directory search", "text writer"):
                        self.assertFalse(builds[0][builds[0].index("--manifest-path") + 1].exists())
                self.assertNotIn("seed-driver", builds[-1])
                self.assertIn(bridge if needs_bridge else compiler, builds[-1])
                for args in builds:
                    self.assertIn(runtime, args)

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
