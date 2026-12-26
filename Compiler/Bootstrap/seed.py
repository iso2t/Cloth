#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

# See Compiler/README.rst#install-the-first-seed

"""Build or install a self-hosted Cloth compiler for the current host."""

import argparse
from contextlib import contextmanager
import hashlib
from io import BytesIO
import json
import os
from pathlib import Path
import platform
import re
import shutil
import subprocess
import sys
import tempfile
import time
from urllib.error import HTTPError
from urllib.request import Request, urlopen
import zipfile


TOOLS = Path(__file__).resolve().parent
PROJECT = TOOLS.parent
ROOT = PROJECT.parent
SEED = PROJECT / "build/self-host"
# The original prerelease predates signed manifests. Keep it for the first
# bootstrap and offline copies of that release. New manifests live on GitHub.
LEGACY = TOOLS / "seeds.json"
REPOSITORY = "iso2t/Cloth"
LATEST = f"https://api.github.com/repos/{REPOSITORY}/releases/latest"
WORKFLOW = f"{REPOSITORY}/.github/workflows/bootstrap-seeds.yml"
# Keep the version 1 archive layout compatible with already published seeds.
COMPILER = "Bootstrap.exe" if os.name == "nt" else "Bootstrap"
DRIVER = "cloth.exe" if os.name == "nt" else "cloth"
LINKER = TOOLS / ("llvm-link.cmd" if os.name == "nt" else "llvm-link")
STDLIB = "lib/cloth/stdlib"
LLVM_CONFIG = os.environ.get("LLVM_CONFIG", "llvm-config")
LICENSES = (
    "LICENSE",
    "ThirdParty/musubi/LICENSE",
    "ThirdParty/musubi/UNICODE-LICENSE",
    "ThirdParty/unicode/LICENSE",
    "ThirdParty/utf8proc/LICENSE.md",
)


def host():
    machine = platform.machine().lower()
    arch = {"amd64": "x86_64", "arm64": "aarch64"}.get(machine, machine)
    return f"{sys.platform}-{arch}"


def output(*command, **kwargs):
    return subprocess.check_output(command, text=True, **kwargs).strip()


def digest(path):
    with path.open("rb") as source:
        return hashlib.file_digest(source, "sha256").hexdigest()


def runtime(target):
    if not re.fullmatch(r"[A-Za-z0-9_]+-[A-Za-z0-9_.-]+", target):
        raise ValueError(f"invalid compiler target {target!r}")
    return f"lib/cloth/{target}/libcloth_runtime.a"


# Only the temporary seed driver needs the old spelling. Restrict expansion
# to flat lists and the compiler's side-effect-free reads. Duplicating
# an arbitrary expression would change its evaluation.
QUOTED = r'''(?:"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*')'''
ATOM = rf"(?:{QUOTED}|-?[\w.:]+)"
ITEM = re.compile(rf"{ATOM}(?: \+ {ATOM})?")
ACCESSOR = r"(?:at|declaration|get|node|operand|payload|peek|syntax|token)\((?:[\w.]+(?:, \w+| \+ \d+)?)?\)"
READ = rf"(?:\w+\.)*(?:{ACCESSOR}|\w+(?:\[\w+(?: - \d+)?\])?)(?:\.\w+|::size)*"
GROUP = re.compile(
    rf"//[^\n]*|/\*[\s\S]*?\*/|{QUOTED}|"
    # Anchor the whole read so that 'a + b' cannot expand just 'b'.
    rf"(?P<prefix>(?:\A|\breturn\b|\belse\b|[(),=]|&&|\|\|)\s*)"
    rf"(?P<left>{READ}) (?P<op>==|!=) (?P<join>[|&])\("
    rf"(?P<items>{ITEM.pattern}(?:,\s*{ITEM.pattern})+)\)"
)


# Some seeds understand "when" but predate guards. Only translate
# the forms used by the temporary driver. Both compared stages use Cloth.
SEED_TOKEN = re.compile(rf"//[^\n]*|/\*[\s\S]*?\*/|{QUOTED}|\.\.\.|\.\.=|===|[=!<>:]=|\|\||\w+|\S")


def seed_tokens(source):
    tokens = [m for m in SEED_TOKEN.finditer(source) if not m[0].startswith(("//", "/*"))]
    words = [m[0] for m in tokens]
    stack, close = [], {}
    for i, word in enumerate(words):
        if word in ("(", "[", "{"):
            stack.append(i)
        elif word in (")", "]", "}") and stack:
            close[stack.pop()] = i
    return tokens, words, close


def seed_text_writer(source):
    # Only the temporary bridge needs the old scalar-array binding. Leave
    # the actual case mapping and replacement loops in the standard library.
    source = source.replace('= intrinsic "string.split_char";', '= split(separator::str);')
    return re.sub(r'    fn<string> reserveText\([^\n]*"string\.writer\.reserve";.*?'
                  r'    typedef<struct> TextWriter \{.*?\n    \}', '''    fn<string> encodeChars(char[] scalars) = intrinsic "string.encode_chars";
    typedef<struct> TextWriter {
        char[] scalars;
        pub fn<self> measure() = {[]};
        pub mt appendChar(char scalar) { scalars.append(scalar); }
        pub mt appendText(string part) { for (char scalar <- part.toChars()) scalars.append(scalar); }
        pub mt reserve() { scalars = []; }
        pub mt<string> finish() = encodeChars(scalars);
    }''', source, flags=re.S)


def seed_text_bindings(library):
    # Keep these fallbacks local to the temporary driver. Both compared
    # stages import the real bindings and use the newly built runtime.
    replacements = {
        "numeric": ('= intrinsic "integer.format";', '= toStringRadix(10);'),
        "files": ('= intrinsic "io.file.read_text";', '''{
            unsigned int<8>[]? bytes, FileError? error = read(maxBytes);
            if (bytes == null) return null, error;
            return std::decodeUtf8(bytes), error;
        }'''),
        "strings": ('= intrinsic "text.utf8.encode";', '''{
        unsigned int<8>[] bytes = [];
        bytes.reserve(text::size);
        for (def i <- 0..text::size) {
            unsigned int n := text.charAt(i).toInt() -> unsigned int;
            if (n < 128) {
                bytes.append(n -> unsigned int<8>);
                continue;
            }
            if (n < 2048) bytes.append((192 + n / 64) -> unsigned int<8>);
            else {
                if (n < 65536) bytes.append((224 + n / 4096) -> unsigned int<8>);
                else {
                    bytes.append((240 + n / 262144) -> unsigned int<8>);
                    bytes.append((128 + n / 4096 % 64) -> unsigned int<8>);
                }
                bytes.append((128 + n / 64 % 64) -> unsigned int<8>);
            }
            bytes.append((128 + n % 64) -> unsigned int<8>);
        }
        return bytes;
    }'''),
    }
    for module, (binding, body) in replacements.items():
        path = library / "std" / f"{module}.co"
        if not path.is_file():
            continue
        source = path.read_text(encoding="utf-8")
        if binding in source:
            if module == "files":
                source = 'using std::strings;\n' + source
            path.write_text(source.replace(binding, body), encoding="utf-8")


def seed_primitive_receivers(source):
    # Older drivers treat the first written argument as the receiver.
    # Qualify only calls to methods declared in the same primitive family.
    tokens, words, close = seed_tokens(source)
    insertions = []
    for i, word in enumerate(words):
        if not word.startswith('"primitive.') or words[i - 3:i] != ["typedef", "<", "intrinsic"]:
            continue
        start = words.index("{", i)
        end = close[start]
        declarations = {words.index("(", j, end) - 1 for j in range(start, end) if words[j] == "mt"}
        methods = {words[j] for j in declarations}
        for j in range(start + 1, end):
            if (words[j] in methods and words[j + 1] == "(" and j not in declarations
                    and words[j - 1] != "." and words[j - 2:j] != [":", ":"]):
                insertions.append(tokens[j].start())
    for pos in reversed(insertions):
        source = source[:pos] + "self." + source[pos:]
    return source


def seed_control_flow(source, legacy_matches):
    if "|" not in source and "..." not in source:
        return source
    tokens, words, close = seed_tokens(source)
    nullable_results = {}
    for i, word in enumerate(words):
        # Older seeds need explicit local types for nullable results of
        # functions and methods declared in the same file.
        if (word in ("fn", "mt") and i + 6 < len(words) and words[i + 1] == "<"
                and words[i + 3:i + 5] == ["?", ">"] and words[i + 6] == "("):
            nullable_results[words[i + 5]] = words[i + 2] + "?"
    opened = {end: start for start, end in close.items()}

    # Skip nested delimiters so arguments, literals and nested matches keep
    # their own separators. The outer loop visits each nested match in turn.
    def find(start, stop, delimiter):
        while start < stop and words[start] != delimiter:
            start = close.get(start, start) + 1
        return start

    def pipes(start, stop):
        # A comparison such as == |(a, b) owns its prefix pipe.
        while start < stop:
            pipe = find(start, stop, "|")
            if pipe >= stop:
                return
            if not (words[pipe - 1] in ("when", "is", "==", "!=", "===", "<", ">", "<=", ">=", ":")
                    and pipe + 1 < stop and words[pipe + 1] == "("):
                yield pipe
            start = pipe + 1

    def suffix(first, end):
        # As in suffixGuard, the last pair of pipes delimits the guard.
        # Earlier pipes may be bitwise OR in the value or match pattern.
        opening = max(pipes(first, end), default=None)
        if opening is None:
            raise ValueError("expected '|condition|' in a compiler statement or match arm")
        return opening

    def statement_start(end):
        # Skip calls, subscripts and returned literals as a unit. A '}' on
        # its own can also end the preceding statement's block.
        while end and words[end - 1] not in (";", "{"):
            pos = opened.get(end - 1, end - 1)
            if words[end - 1] == "}" and (not pos or words[pos - 1] not in ("return", "=")):
                break
            end = pos
            if words[end] in ("return", "break", "continue"):
                break
        return end

    def condition(opening, end, keep_pipes=False):
        # Only top-level commas separate tests. Keep || inside its test.
        tests = []
        start = opening + 1
        while start < end:
            comma = find(start, end, ",")
            tests.append(source[tokens[start].start():tokens[comma - 1].end()])
            start = comma + 1
        test = tests[0] if len(tests) == 1 else "(" + ") && (".join(tests) + ")"
        return f"|{test}|" if keep_pipes else f"if ({test})"

    def is_block(start, stop):
        # Mirror armBlock in the parser. Keep '=' and ';' on struct literals.
        if words[start] != "{" or close[start] != stop - 1:
            return False
        first, last = start + 1, stop - 1
        if first == last or words[first] in ("for", "while") or find(first, last, ";") < last:
            return True
        # A lone conditional or nested match ends at its closing brace.
        return (words[last - 1] == "}" and find(first, last, ",") == last
                and (words[first] == "if" or find(first, last, "...") < last))

    def capture(dots):
        # Driver matches name the result of a call at the start of a
        # statement, in a return or in a binding. Evaluate that call once.
        subject = words[dots + 1]
        start = statement_start(dots)
        value = start + 1 if words[start] == "return" else start
        binding = min(find(value, dots, ":="), find(value, dots, "="))
        if binding < dots:
            value = binding + 1
        kind = "def"
        callee = value + 2 if words[value:value + 2] == ["self", "."] else value
        if close.get(callee + 1) == dots - 1:
            kind = nullable_results.get(words[callee], kind)
        prefix = source[tokens[start].start():tokens[value].start()]
        expr = source[tokens[value].start():tokens[dots].start()].rstrip()
        edits.append((tokens[start].start(), tokens[dots + 1].end(), f"{kind} {subject} := {expr}; {prefix}{subject}..."))

    edits = []
    header_end = -1
    for i, word in enumerate(words):
        if i <= header_end:
            continue
        if word in ("fn", "mt", "typedef"):
            # The compiler's contracts are side-effect-free assertions. Omit
            # them only in the temporary driver built by a pre-guard seed.
            opening = i + 1
            while opening < len(words) and words[opening] not in ("|", "{", "=", ";", "}"):
                opening = close.get(opening, opening) + 1
            if opening < len(words) and words[opening] == "|":
                end = next(pipes(opening + 1, len(words)), None)
                if end is None or end + 1 >= len(words) or words[end + 1] not in ("{", "=", ";"):
                    raise ValueError("expected a closing '|' in a compiler declaration guard")
                edits.append((tokens[opening].start(), tokens[end].end(), ""))
                header_end = end
        if word in ("for", "while") and i + 1 in close:
            opening = close[i + 1] + 1
            if opening < len(words) and words[opening] == "|":
                end = next(pipes(opening + 1, len(words)), None)
                if end is None:
                    raise ValueError("expected a closing '|' in a compiler loop guard")
                edits.append((tokens[opening].start(), tokens[end].end(), condition(opening, end)))
        if word == "|" and i + 1 < len(words) and words[i + 1] == ";":
            first = statement_start(i)
            opening = suffix(first, i)
            action = source[tokens[first].start():tokens[opening].start()].rstrip()
            edits.append((tokens[first].start(), tokens[i].end(), condition(opening, i) + " " + action))
        if word != "..." or i + 1 == len(words):
            continue
        brace = i + 1
        if words[brace].isidentifier() and words[brace + 1:brace + 2] == ["{"]:
            capture(i)
            brace += 1
        if words[brace] != "{":
            continue
        arm, end = brace + 1, close[brace]
        fallback = False
        while arm < end and words[arm] == "when":
            first = arm + 1
            assign = find(first, end, "=")
            semi = find(assign + 1, end, ";")
            if semi >= end:
                raise ValueError("expected '= body;' in a compiler match arm")
            guarded = words[assign - 1] == "|"
            # The compiler uses guarded wildcards as a trailing sequence.
            # A single fallback block can return a value or jump out of
            # the enclosing loop, just like the original arms.
            if fallback or (words[first] == "_" and guarded):
                if words[first] != "_":
                    raise ValueError("expected only wildcards after a guarded wildcard in the seed driver")
                prefix = "else" if fallback else ("else {" if legacy_matches else "when _ = {")
                tail = ""
                if guarded:
                    prefix += " " + condition(first + 1, assign - 1)
                else:
                    tail = " }" if legacy_matches else " };"
                if not is_block(assign + 1, semi):
                    prefix += " {"
                    tail = "; }" + tail
                edits.append((tokens[arm].start(), tokens[assign].end(), prefix))
                edits.append((tokens[semi].start(), tokens[semi].end(), tail))
                fallback = guarded
                arm = semi + 1
                continue
            if guarded:
                opening = suffix(first, assign - 1)
                # Seeds with 'when' still need a single predicate per arm.
                guard = condition(opening, assign - 1, keep_pipes=not legacy_matches)
                if legacy_matches and tokens[opening - 1].end() == tokens[opening].start():
                    guard = " " + guard
                edits.append((tokens[opening].start(), tokens[assign - 1].end(), guard))
            if legacy_matches:
                if words[first] == "_":
                    edits.append((tokens[arm].start(), tokens[first].end(), "else"))
                else:
                    edits.append((tokens[arm].start(), tokens[arm].end(), ""))
            if words[assign + 1] in ("return", "break", "continue"):
                edits.append((tokens[assign].start(), tokens[assign].end(), "{" if legacy_matches else "= {"))
                edits.append((tokens[semi].start(), tokens[semi].end(), "; }" if legacy_matches else "; };"))
            elif legacy_matches and is_block(assign + 1, semi):
                edits.append((tokens[assign].start(), tokens[assign].end(), ""))
                edits.append((tokens[semi].start(), tokens[semi].end(), ""))
            arm = semi + 1
        if fallback:
            raise ValueError("expected an unguarded wildcard at the end of a seed driver match")
    parts, pos = [], 0
    for start, end, replacement in sorted(edits):
        parts.extend((source[pos:start], replacement))
        pos = end
    return "".join(parts) + source[pos:]


def seed_source(source, enums, legacy_matches=True):
    def expand(match):
        if not match["left"]:
            return match[0]
        items = ITEM.findall(match["items"])
        if items[0].startswith("."):
            owners = [name for name, cases in enums.items() if set(items) <= cases]
            if len(owners) != 1:
                raise ValueError(f"qualify ambiguous enum cases for the older seed: {match[0]}")
            items = [owners[0] + item for item in items]
        join = " || " if match["join"] == "|" else " && "
        expanded = join.join(f"{match['left']} {match['op']} {item}" for item in items)
        return f"{match['prefix']}({expanded})"

    source = seed_control_flow(source, legacy_matches)
    return GROUP.sub(expand, source) if legacy_matches else source


def seed_project(project):
    shutil.copyfile(PROJECT / "build.k", project / "build.k")
    for name in ("Frontend", "Backend", "Diagnostics", "Support", "Runtime/include", "ThirdParty"):
        shutil.copytree(PROJECT / name, project / name)
    # Older compilers need public bindings for methods lowered in a
    # consumer. Only the temporary driver gets the old Support interface.
    api = project / "Support/src/api.co"
    source = api.read_text(encoding="utf-8")
    source = re.sub(r"^fn(?=(?:<usize>)? (?:createNativeBuffer|releaseNativeBuffer|reserveStorage)\()",
                    "pub fn", source, flags=re.MULTILINE)
    api.write_text(source, encoding="utf-8")


def seed_paths(library):
    # The older driver imports paths through std::files. Keep its original
    # single-call binding in the temporary library only.
    paths = library / "std/paths.co"
    source = paths.read_text(encoding="utf-8")
    source = re.sub(r"    final typedef<class> DirectorySearch \{[^{}]*\}\s*"
                    r"fn<string\[\]\?> readDirectory\(string spelling\) \{[^{}]*\}",
                    '    fn<string[]?> readDirectory(string spelling) = intrinsic "io.path.read_directory";', source)
    source = source.replace("using std::memory;\n", "").replace("std::move(names)", "names")
    paths.write_text(source, encoding="utf-8")


def legacy_sources(project, library, legacy_matches):
    sources = {}
    enums = {}
    for path in project.rglob("*"):
        if path.suffix not in (".co", ".clib") or path == project / "Frontend/src/main.co":
            continue
        source = sources[path] = path.read_text(encoding="utf-8")
        # A shorthand group must identify a single plain enum in the compiler.
        for name, body in re.findall(r"typedef<enum>\s+(\w+)\s*\{\s*pub\s*\{([\w,\s]+);", source):
            enums[name] = {"." + case.strip() for case in body.split(",")}
    for path, source in sources.items():
        # The compiler uses OwningList only. Let an older seed check the
        # other collections without knowing their private forwarding intrinsic.
        if path == library / "std/collections.co":
            source = source.replace('= intrinsic "collections.forward";', '= value;')
            source = source.replace("acquire(std::move(value))", "acquire(value)")
            source = source.replace("using std::memory;\n", "")
        # Older compilers acquire named handles directly and cannot move
        # a narrowed optional into the import table. Adapt only the bridge.
        if path == project / "Frontend/src/semantic/imports.co":
            source = source.replace("using std::memory;\n", "")
            for local in ("unit", "source"):
                source = source.replace(f"table.imports.append(std::move({local}))", f"table.imports.append({local})")
        if '"primitive.' in source:
            source = seed_primitive_receivers(source)
        if "|" in source or "&(" in source or "..." in source:
            source = seed_source(source, enums, legacy_matches)
        if source != sources[path]:
            path.write_text(source, encoding="utf-8")


def build(shuttle, compiler, target, stdlib=None, runtime_dir=None):
    # Keep Shuttle's project graph, native includes and runtime lookup authoritative.
    env = os.environ.copy()
    for name in ("CLOTHC", "CLOTH_RUNTIME_DIR", "CLOTH_STDLIB"):
        env.pop(name, None)
    includes = [output(LLVM_CONFIG, "--includedir"), str(Path(output(LLVM_CONFIG, "--prefix")) / "include")]
    if env.get("C_INCLUDE_PATH"):
        includes.append(env["C_INCLUDE_PATH"])
    env["C_INCLUDE_PATH"] = os.pathsep.join(dict.fromkeys(includes))
    env["CLOTH_BOOTSTRAP_TARGET"] = target

    def compile_driver(tool, *targets, project=PROJECT, library=stdlib):
        args = [shuttle, "build", *targets, "--manifest-path", project, "--cc", LINKER]
        if tool:
            args.extend(["--compiler", tool])
        if library:
            args.extend(["--stdlib", library])
        if runtime_dir:
            args.extend(["--runtime-dir", runtime_dir])
        # Keep runtime diagnostic sites independent of the checkout and
        # staging directories, including when the driver finds its own stdlib.
        bundled = library or (tool or SEED / COMPILER).parent / STDLIB
        built = Path(output(*args, env=dict(env,
            CLOTH_BOOTSTRAP_SOURCE_PREFIX=str(project.parent.resolve()) + os.sep,
            CLOTH_BOOTSTRAP_STDLIB_PREFIX=str(bundled.resolve()) + os.sep)))
        if output(built, "--print-target") != target:
            raise ValueError(f"rebuilt compiler does not target {target}")
        return built

    # Both compared stages compile the unmodified sources.
    if stdlib:
        seed = compiler or SEED / COMPILER
        with tempfile.TemporaryDirectory(dir=stdlib.parent) as tmp:
            project = Path(tmp)

            probe = project / "probe.co"
            ir = project / "probe.ll"

            def accepts(source, *options):
                probe.write_text(source, encoding="utf-8")
                result = subprocess.run([seed, *options, "--src", probe],
                                        env=dict(env, CLOTH_BOOTSTRAP_SOURCE_PREFIX=str(project.resolve()) + os.sep),
                                        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                if result.returncode == 1:
                    return False
                result.check_returncode()
                return True

            # Syntax alone cannot distinguish seeds that embed absolute
            # paths or omit automatic ownership cleanup. Either changes stage 1.
            # Char.toUpperCase calls mapCase with an implicit receiver.
            probe_source = ("using std::collections; using std::memory; "
                            "fn<usize> raw() = interop<C> { return 1; }; "
                            "pub final typedef<class> Buffer { pub mt<usize> handle() = raw(); } "
                            "typedef<class> Child {} typedef<class> Local { def<Child> child = Child::new; "
                            "def<Child[]> children = [Child::new]; } "
                            "pub fn test(bool ok) |ok, ok| { def item := Local::new; Child::new; "
                            "Child? c = Child::new; def items := std::OwningList<Child>::new; "
                            "if (c != null) items.append(std::move(c)); "
                            "ok... value { when _ |value| = return; when _ = {}; } } "
                            "fn<int[]> makeArray() = [42]; "
                            "pub fn replace() { int[] data = []; data = makeArray(); } "
                            "pub fn<char> upper(char ch) = ch.toUpperCase();")
            def probe_driver(library):
                return accepts(probe_source, "--kind", "library", "--module-name", "Probe", "--stdlib", library,
                               "--emit", "llvm-ir", "-o", ir)

            library = stdlib
            supported = probe_driver(library)
            if not supported:
                # A driver can require explicit moves and still predate the
                # writer bindings. Probe ownership again with just that change.
                primitive = Path("std/primitive.co")
                source = (stdlib / primitive).read_text(encoding="utf-8")
                adapted = seed_text_writer(source)
                if adapted != source:
                    library = shutil.copytree(stdlib, project / "stdlib")
                    (library / primitive).write_text(adapted, encoding="utf-8")
                    seed_text_bindings(library)
                    supported = probe_driver(library)
            module = ir.read_bytes() if supported else b""
            required = (b'c"probe.co\\00"', b"@cloth_rt_object_cleanup(", b"@cloth_rt_object_field(", b"@cloth_rt_object_members(")
            # Previous seeds detached discarded instances instead of destroying them.
            detaches = re.search(rb"@cloth_rt_object_cleanup\([^,\n]+, i8 1\)", module)
            # Older compilers emit a second, heap-cell entry point for
            # exported functions even when their source never allocates.
            cell_exports = b"@cloth_heap_v1_" in module
            legacy = detaches or cell_exports or not all(marker in module for marker in required)
            copy_project = legacy or b"@cloth_private_v1_" not in module
            directories = not legacy and accepts("using std::paths;", "--stdlib", library)
            if copy_project or not directories or library != stdlib:
                print("Building a compatibility driver with the older seed", flush=True)
                if not directories:
                    if library == stdlib:
                        library = shutil.copytree(stdlib, project / "stdlib")
                    seed_paths(library)
                if copy_project:
                    seed_project(project)
                if legacy:
                    legacy_matches = not accepts("fn test(bool ok) { ok... { when _ = {}; } }", "-P")
                    legacy_sources(project, library, legacy_matches)
                bridge = compile_driver(seed, "seed-driver", project=project if copy_project else PROJECT,
                                        library=library)
                return compile_driver(bridge)
            # The compiler assigns returned arrays to existing variables.
            # A seed that still copies those buffers changes stage 1, but
            # already understands the current source without any rewrites.
            result = re.search(rb"call [^\n]*@cloth\.makeArray\(\)(.*?)\n}", module, re.S)
            if not result or b"@cloth_rt_array_assign(" in result[1]:
                print("Building a compatibility driver for array result transfers", flush=True)
                return compile_driver(compile_driver(seed, "seed-driver"))
    return compile_driver(compiler)


def write_package(stage, metadata, directory):
    label = f"cloth-seed-{metadata['target']}-llvm{metadata['llvm'].split('.')[0]}-{metadata['revision'][:12]}"
    archive = directory / (label + ".zip")
    paths = {path.relative_to(stage).as_posix(): path for path in stage.rglob("*") if path.is_file()}
    paths.update({name: (ROOT if name == "LICENSE" else PROJECT) / name for name in LICENSES})
    files = {name: digest(path) for name, path in sorted(paths.items())}
    manifest = (json.dumps({**metadata, "files": files}, indent=2, sort_keys=True) + "\n").encode()
    # ZIP defaults would otherwise include the build time and local file permissions.
    with tempfile.TemporaryDirectory(dir=directory) as tmp:
        packed = Path(tmp) / archive.name
        with zipfile.ZipFile(packed, "w") as bundle:
            for name in [*files, "seed.json"]:
                info = zipfile.ZipInfo(name)
                info.create_system = 3
                info.external_attr = (0o100755 if name == COMPILER else 0o100644) << 16
                data = manifest if name == "seed.json" else paths[name].read_bytes()
                bundle.writestr(info, data, compress_type=zipfile.ZIP_DEFLATED)
        checksum = f"{digest(packed)}  {archive.name}\n"
        sidecar = Path(tmp) / (archive.name + ".sha256")
        sidecar.write_text(checksum, encoding="ascii")
        packed.replace(archive)
        sidecar.replace(directory / sidecar.name)
    print(checksum.strip())
    print(archive)
    return archive


def build_stages(shuttle, compiler, target, stage, *, name=COMPILER, single_stage=False):
    print(f"Building stage 1 with {compiler or SEED / COMPILER}", flush=True)
    start = time.perf_counter()
    first = build(shuttle, compiler, target, stage / STDLIB, stage / "lib/cloth")
    print(f"Built stage 1 in {time.perf_counter() - start:.2f}s", flush=True)
    # Shuttle reuses the same output path. Keep stage 1 alongside the freshly
    # built libraries so it can discover both of them during the second build.
    with tempfile.NamedTemporaryFile(dir=stage, suffix=Path(COMPILER).suffix, delete=False) as tmp:
        saved = Path(tmp.name)
    try:
        shutil.copy2(first, saved)
        if not single_stage:
            print("Rebuilding with stage 1 and its bundled libraries", flush=True)
            start = time.perf_counter()
            second = build(shuttle, saved, target)
            print(f"Built stage 2 in {time.perf_counter() - start:.2f}s", flush=True)
            checksum = digest(second)
            if digest(saved) != checksum:
                raise ValueError("stage 1 and stage 2 executables differ")
            print(f"Verified {target} stage 1 and stage 2: {checksum}")
        saved.replace(stage / name)
    finally:
        saved.unlink(missing_ok=True)


def rebuild(args):
    stage = args.output.resolve()
    if stage == SEED.resolve():
        raise ValueError("rebuild output must be separate from the installed seed")
    compiler = args.compiler.resolve() if args.compiler else None
    if compiler is None and not (SEED / COMPILER).is_file():
        raise ValueError(f"missing {SEED / COMPILER}. Run {Path(sys.executable).name} Compiler/Bootstrap/seed.py fetch first.")
    target = output(compiler or SEED / COMPILER, "--print-target")
    # The C toolchain's triple can differ from the release compiler's triple.
    archive = stage / runtime(target)
    if archive != args.runtime.resolve():
        archive.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(args.runtime, archive)
    build_stages(args.shuttle, compiler, target, stage, name=DRIVER, single_stage=args.single_stage)
    print(f"Built {stage / DRIVER}")


def package(args):
    compiler = args.compiler.resolve() if args.compiler else SEED / COMPILER
    target = output(compiler, "--print-target")
    runtime_path = runtime(target)
    stdlib = PROJECT / "Stdlib/StandardLibrary/src"
    metadata = {
        "format": 1,
        "revision": output("git", "-C", ROOT, "rev-parse", "HEAD"),
        "host": host(),
        "target": target,
        "llvm": output(LLVM_CONFIG, "--version"),
    }
    args.output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=args.output) as tmp:
        stage = Path(tmp).resolve()
        (stage / runtime_path).parent.mkdir(parents=True)
        shutil.copyfile(args.runtime, stage / runtime_path)
        for source in stdlib.rglob("*"):
            if source.suffix not in (".co", ".clib") or not source.is_file():
                continue
            dest = stage / STDLIB / source.relative_to(stdlib)
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(source, dest)

        build_stages(args.shuttle, compiler if args.compiler else None, target, stage)
        metadata["version"] = output(stage / COMPILER, "--version")
        write_package(stage, metadata, args.output)


def release_tag(tag):
    if (not isinstance(tag, str) or not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9._-]*", tag)
            or ".." in tag or tag.endswith((".", ".lock"))):
        raise ValueError("invalid seed release tag")
    return tag


def manifest(args):
    """Index the verified Actions ZIPs without repacking them."""
    tag = release_tag(args.tag)
    revision = output("git", "-C", ROOT, "rev-parse", "HEAD")
    hosts = {}
    for asset in sorted(args.directory.glob("bootstrap-seed-*.zip")):
        with zipfile.ZipFile(asset) as outer:
            names = sorted(outer.namelist())
            if len(names) != 2 or not names[0].endswith(".zip") or names[1] != names[0] + ".sha256":
                raise ValueError(f"unexpected release asset contents for {asset.name}")
            name, sidecar = names
            archive = outer.read(name)
            checksum = hashlib.sha256(archive).hexdigest()
            if outer.read(sidecar).decode("ascii").split() != [checksum, name]:
                raise ValueError(f"checksum mismatch for {name}")
            with zipfile.ZipFile(BytesIO(archive)) as inner:
                metadata = json.loads(inner.read("seed.json"))
        key = metadata["host"]
        if metadata["revision"] != revision or metadata["format"] != 1:
            raise ValueError(f"wrong revision or seed format in {asset.name}")
        if key in hosts:
            raise ValueError(f"duplicate seed for {key}")
        hosts[key] = dict(asset=asset.name, sha256=digest(asset), seed=name, seed_sha256=checksum)
    if hosts.keys() != {"linux-x86_64", "linux-aarch64", "darwin-aarch64", "win32-x86_64"}:
        raise ValueError(f"expected all four release hosts, found {sorted(hosts)}")
    data = dict(tag=tag, revision=revision, hosts=hosts)
    (args.directory / "seeds.json").write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")


def unpack(bundle, stage):
    manifest = bundle.read("seed.json")
    metadata = json.loads(manifest)
    fields = ("host", "llvm", "target", "version", "revision")
    if not isinstance(metadata, dict) or metadata.get("format") != 1:
        raise ValueError("unsupported seed format")
    if not all(isinstance(metadata.get(key), str) for key in fields) or not isinstance(metadata.get("files"), dict):
        raise ValueError("invalid seed manifest")
    if metadata["host"] != host():
        raise ValueError(f"seed is for {metadata['host']}, this host is {host()}")
    llvm = output(LLVM_CONFIG, "--version")
    if metadata["llvm"].split(".")[0] != llvm.split(".")[0]:
        raise ValueError(f"seed requires LLVM {metadata['llvm']}, found {llvm} via {LLVM_CONFIG}")

    required = {COMPILER, runtime(metadata["target"]), f"{STDLIB}/Library.co", f"{STDLIB}/std/prelude.co"}
    files = metadata["files"]
    names = bundle.namelist()
    if not required.issubset(files) or set(names) != set(files) | {"seed.json"} or len(names) != len(files) + 1:
        raise ValueError("missing, duplicate or unexpected seed files")
    for name, expected in files.items():
        library_source = re.fullmatch(rf"{STDLIB}/(?:[\w-]+/)*[\w-]+\.(?:co|clib)", name)
        if name not in required and name not in LICENSES and not library_source:
            raise ValueError(f"unexpected seed path {name!r}")
        path = stage / name
        path.parent.mkdir(parents=True, exist_ok=True)
        with bundle.open(name) as source, path.open("xb") as dest:
            shutil.copyfileobj(source, dest)
        if digest(path) != expected:
            raise ValueError(f"checksum mismatch for {name}")
    (stage / COMPILER).chmod(0o755)
    (stage / "seed.json").write_bytes(manifest)
    return metadata


def smoke_test(stage, metadata, work):
    compiler = stage / COMPILER
    target = metadata["target"]
    if (output(compiler, "--print-target", cwd=work) != target
            or output(compiler, "--version", cwd=work) != metadata["version"]):
        raise ValueError("seed compiler does not match its manifest")
    # An unrelated working directory and no --stdlib exercise installed library discovery.
    sample = 'using std::console; pub fn main() { std::println("Cloth seed"); }\n'
    (work / "main.co").write_text(sample, encoding="utf-8")
    subprocess.run([compiler, "--kind", "executable", "--src", "main.co", "--emit-object", "main.o"],
                   check=True, cwd=work)
    cc = os.environ.get("CC", "gcc" if os.name == "nt" else "cc")
    lib = "-lshell32" if os.name == "nt" else "-lm"
    subprocess.run([cc, "main.o", stage / runtime(target), lib, "-o", "main.exe"], check=True, cwd=work)
    if output(work / "main.exe", cwd=work) != "Cloth seed":
        raise ValueError("seed smoke test produced unexpected output")


def destination(path):
    dest = path.absolute()
    if dest.exists() or dest.is_symlink():
        raise ValueError(f"seed destination already exists: {dest}")
    return dest


@contextmanager
def checked_zip(archive, sha256):
    # Check the trusted digest before interpreting or executing anything in the archive.
    with archive.open("rb") as source:
        if hashlib.file_digest(source, "sha256").hexdigest() != sha256.lower():
            raise ValueError(f"SHA-256 mismatch for {archive}")
        with zipfile.ZipFile(source) as bundle:
            yield bundle


def install_archive(dest, archive, sha256, revision=None, *, update=False):
    with checked_zip(archive, sha256) as bundle:
        dest.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=dest.parent) as tmp:
            stage = Path(tmp) / "seed"
            metadata = unpack(bundle, stage)
            if revision and metadata["revision"] != revision:
                raise ValueError(f"seed does not match release revision {revision}")
            with tempfile.TemporaryDirectory() as work:
                smoke_test(stage, metadata, Path(work))
            if revision:
                (stage / "release.sha256").write_text(sha256 + "\n", encoding="ascii")
            if update:
                backup = Path(tempfile.mkdtemp(prefix="previous-seed-", dir=dest.parent)) / dest.name
                dest.rename(backup)
                try:
                    stage.rename(dest)
                except OSError:
                    backup.rename(dest)
                    raise
                print(f"Saved previous seed at {backup}")
            else:
                stage.rename(dest)
    print(f"Installed {metadata['version']} for {metadata['target']} at {dest}")


def install(args):
    install_archive(destination(args.destination), args.archive, args.sha256)


def download(tag, name, path):
    if not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9._-]*", name):
        raise ValueError("invalid release asset name")
    url = f"https://github.com/{REPOSITORY}/releases/download/{tag}/{name}"
    print(f"Fetching {url}", flush=True)
    with urlopen(url, timeout=60) as response, path.open("xb") as out:
        shutil.copyfileobj(response, out)


def latest_release(directory):
    request = Request(LATEST)
    if token := os.environ.get("GITHUB_TOKEN"):
        request.add_unredirected_header("Authorization", f"Bearer {token}")
    try:
        with urlopen(request, timeout=60) as response:
            latest = json.load(response)
    except HTTPError as error:
        # GitHub excludes prereleases from /latest. Only use the original
        # bootstrap when no full release exists, never on verification errors.
        error.close()
        if error.code != 404:
            raise
        print("No full release yet. Using the original bootstrap prerelease.")
        return json.loads(LEGACY.read_text(encoding="utf-8"))

    tag = release_tag(latest["tag_name"])
    path = directory / "seeds.json"
    bundle = directory / "seeds.json.sigstore.json"
    download(tag, path.name, path)
    download(tag, bundle.name, bundle)
    release = json.loads(path.read_bytes())
    if not isinstance(release, dict) or release.get("tag") != tag:
        raise ValueError(f"invalid manifest for release {tag}")
    revision = release.get("revision")
    if not isinstance(revision, str) or not re.fullmatch(r"[0-9a-f]{40}", revision):
        raise ValueError(f"invalid manifest for release {tag}")
    # Require the exact workflow and source commit before trusting any hashes.
    try:
        subprocess.run(["gh", "attestation", "verify", path, "--bundle", bundle,
                        "--repo", REPOSITORY, "--signer-workflow", WORKFLOW,
                        "--source-ref", "refs/heads/master", "--source-digest", revision,
                        "--deny-self-hosted-runners"], check=True)
    except FileNotFoundError as error:
        raise ValueError("install GitHub CLI (gh) to verify the release attestation") from error
    except subprocess.CalledProcessError as error:
        raise ValueError(f"failed to verify seed manifest attestation for {tag}") from error
    return release


def current_seed(dest, release, checksum):
    if dest.is_symlink() or not (dest / COMPILER).is_file() or not (dest / "seed.json").is_file():
        raise ValueError(f"cannot update unrecognized seed directory: {dest}")
    installed = json.loads((dest / "seed.json").read_bytes())
    original = json.loads(LEGACY.read_text(encoding="utf-8"))
    if release["tag"] == original["tag"] and installed["revision"] != original["revision"]:
        raise ValueError("refusing to replace an installed seed with the original prerelease")
    marker = dest / "release.sha256"
    if marker.is_file():
        return installed["revision"] == release["revision"] and marker.read_text().strip() == checksum
    # Installs from before the updater only have seed.json.
    if installed["revision"] != original["revision"]:
        raise ValueError(f"move the locally installed seed aside before updating: {dest}")
    return installed["revision"] == release["revision"]


def fetch(args):
    update = args.update and args.destination.exists()
    dest = args.destination.absolute() if update else destination(args.destination)
    if args.manifest and not args.archive:
        raise ValueError("--manifest requires --archive")
    with tempfile.TemporaryDirectory() as tmp:
        directory = Path(tmp)
        asset = args.archive
        if asset is None:
            release = latest_release(directory)
        else:
            release = json.loads((args.manifest or LEGACY).read_text(encoding="utf-8"))
        pin = release["hosts"].get(host())
        if not pin:
            raise ValueError(f"no seed for {host()} in {release['tag']}")
        if update and current_seed(dest, release, pin["seed_sha256"]):
            print(f"Already using {release['tag']} for {host()}")
            return
        if asset is None:
            asset = directory / "asset.zip"
            download(release["tag"], pin["asset"], asset)

        # Authenticate both ZIPs independently of the bundled checksum file.
        archive = directory / "seed.zip"
        name = pin["seed"]
        with checked_zip(asset, pin["sha256"]) as bundle:
            if sorted(bundle.namelist()) != [name, name + ".sha256"]:
                raise ValueError(f"unexpected release asset contents for {name}")
            with bundle.open(name) as source, archive.open("xb") as out:
                shutil.copyfileobj(source, out)
        install_archive(dest, archive, pin["seed_sha256"], release["revision"], update=update)


def verify(args):
    compiler = SEED / COMPILER
    target = output(compiler, "--print-target")
    expected = digest(compiler)
    # Leave compiler selection to bootstrap-seed in build.k, just as on a fresh checkout.
    rebuilt = build(args.shuttle, None, target)
    if digest(rebuilt) != expected or digest(compiler) != expected:
        raise ValueError("the installed seed and rebuild differ")
    print(f"Verified {target} rebuild: {expected}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    pack = commands.add_parser("package", help="bootstrap twice and package matching executables")
    pack.add_argument("--compiler", type=Path, help="starter compiler (default: installed seed)")
    pack.add_argument("--runtime", type=Path, required=True, help="freshly built C runtime archive")
    pack.add_argument("--shuttle", default="shuttle")
    pack.add_argument("--output", type=Path, default=PROJECT / "build/seeds")
    pack.set_defaults(action=package)
    builder = commands.add_parser("rebuild", help="rebuild the compiler and compare stages by default")
    builder.add_argument("--compiler", type=Path, help="starter compiler (default: installed seed)")
    builder.add_argument("--single-stage", action="store_true", help="stop after the first build")
    builder.add_argument("--shuttle", default="shuttle")
    builder.add_argument("--runtime", type=Path, required=True, help="freshly built C runtime archive")
    builder.add_argument("--output", type=Path, required=True, help="build directory containing the current stdlib")
    builder.set_defaults(action=rebuild)
    index = commands.add_parser("manifest", help="prepare a release manifest from verified Actions ZIPs")
    index.add_argument("directory", type=Path)
    index.add_argument("--tag", required=True)
    index.set_defaults(action=manifest)
    fetcher = commands.add_parser("fetch", help="download and install the latest release seed for this host")
    fetcher.add_argument("--archive", type=Path, help="use a local copy of the outer release ZIP")
    fetcher.add_argument("--manifest", type=Path, help="trusted seeds.json for an offline release ZIP")
    fetcher.add_argument("--update", action="store_true", help="refresh a previously installed release")
    fetcher.add_argument("--destination", type=Path, default=SEED)
    fetcher.set_defaults(action=fetch)
    unpacker = commands.add_parser("install", help="verify, test and install a trusted seed")
    unpacker.add_argument("archive", type=Path)
    unpacker.add_argument("--sha256", required=True, help="expected SHA-256 of the archive")
    unpacker.add_argument("--destination", type=Path, default=SEED)
    unpacker.set_defaults(action=install)
    check = commands.add_parser("verify", help="rebuild from the installed project seed and compare bytes")
    check.add_argument("--shuttle", default="shuttle")
    check.set_defaults(action=verify)
    args = parser.parse_args()
    try:
        args.action(args)
    except (OSError, KeyError, ValueError, subprocess.CalledProcessError, zipfile.BadZipFile) as error:
        parser.exit(1, f"seed: {error}\n")


if __name__ == "__main__":
    main()
