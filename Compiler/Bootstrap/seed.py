#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

# See Documentation/contributing/Bootstrap.rst
# See Documentation/contributing/Releases.rst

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
from urllib.request import Request, urlopen
import zipfile


TOOLS = Path(__file__).resolve().parent
PROJECT = TOOLS.parent
ROOT = PROJECT.parent
SEED = PROJECT / "build/self-host"
MINIMUM_SEED = (0, 1, 6)
REPOSITORY = "iso2t/Cloth"
LATEST = f"https://api.github.com/repos/{REPOSITORY}/releases/latest"
WORKFLOW = f"{REPOSITORY}/.github/workflows/bootstrap-seeds.yml"
# Keep the version 1 archive layout compatible with already published seeds.
COMPILER = "Bootstrap.exe" if os.name == "nt" else "Bootstrap"
DRIVER = "cloth.exe" if os.name == "nt" else "cloth"
LINKER = TOOLS / ("llvm-link.cmd" if os.name == "nt" else "llvm-link")
STDLIB = "lib/cloth/stdlib"
LLVM_CONFIG = os.environ.get("LLVM_CONFIG", "llvm-config")
LLVM_VERSION = (TOOLS / "llvm-version.txt").read_text(encoding="ascii").strip()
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


def check_clang(driver, version):
    banner = output(driver, "--version").partition("\n")[0]
    if not re.search(rf"\bclang version {re.escape(version)}(?:\s|$)", banner):
        raise ValueError(f"expected Clang {version}, found {banner!r} via {driver}")


def check_toolchain():
    llvm = output(LLVM_CONFIG, "--version")
    if llvm != LLVM_VERSION:
        raise ValueError(f"expected LLVM {LLVM_VERSION}, found {llvm} via {LLVM_CONFIG}")
    check_clang(os.environ.get("CLOTH_CLANG", "clang"), LLVM_VERSION)


def check_seed_sdk(metadata):
    clang = metadata.get("clang", "unspecified")
    if metadata["llvm"] != LLVM_VERSION or clang != LLVM_VERSION:
        raise ValueError(f"seed requires LLVM {metadata['llvm']} and Clang {clang}, "
                         f"expected both to be {LLVM_VERSION}")


def seed_environment(metadata):
    env = os.environ.copy()
    # The 0.1.6 executable reads bitcode with its original LLVM library.
    # Only that executable needs the old Clang. Headers and linking use the new SDK.
    if metadata["version"] == "Cloth Compiler v0.1.6" and "clang" not in metadata:
        if metadata["llvm"] == LLVM_VERSION:
            return env
        previous = {"linux": "18.1.3", "darwin": "18.1.8", "win32": "22.1.8"}.get(sys.platform)
        if metadata["llvm"] == previous:
            driver = env.get("CLOTH_SEED_CLANG")
            if not driver:
                raise ValueError(f"the 0.1.6 seed requires LLVM {previous}. "
                                 f"Set CLOTH_SEED_CLANG to Clang {previous} for the first build.")
            check_clang(driver, previous)
            env["CLOTH_CLANG"] = driver
            if sys.platform == "win32":
                # The isolated Clang 22 directory has no MinGW system headers.
                env.setdefault("C_INCLUDE_PATH", output(LLVM_CONFIG, "--includedir"))
            return env
    check_seed_sdk(metadata)
    return env


def digest(path):
    with path.open("rb") as source:
        return hashlib.file_digest(source, "sha256").hexdigest()


def runtime(target):
    if not re.fullmatch(r"[A-Za-z0-9_]+-[A-Za-z0-9_.-]+", target):
        raise ValueError(f"invalid compiler target {target!r}")
    return f"lib/cloth/{target}/libcloth_runtime.a"


def require_seed_version(banner):
    # A prerelease precedes the corresponding release. Build metadata
    # has no effect on the version, including for locally built compilers.
    if not isinstance(banner, str):
        raise ValueError("missing or invalid seed compiler version")
    match = re.fullmatch(r"Cloth Compiler v([0-9]+\.[0-9]+\.[0-9]+)"
                         r"(-[A-Za-z0-9.-]+)?(?:\+[A-Za-z0-9.-]+)?", banner)
    if match:
        core, prerelease = match.groups()
        version = tuple(map(int, core.split(".")))
        if version > MINIMUM_SEED or (version == MINIMUM_SEED and not prerelease):
            return
    minimum = ".".join(map(str, MINIMUM_SEED))
    raise ValueError(f"this checkout requires cloth-{minimum} or newer, found {banner!r}. "
                     "Run 'make seed' to update the installed seed or select a newer compiler.")


def seed_target(compiler=None):
    if compiler is None:
        compiler = SEED / COMPILER
        if not compiler.is_file():
            raise ValueError(f"missing {compiler}. Run 'make seed' first.")
    try:
        banner = output(compiler, "--version")
    except subprocess.CalledProcessError as error:
        raise ValueError(f"{compiler} could not report its version. Run 'make seed' to update the seed.") from error
    require_seed_version(banner)
    check_toolchain()
    return output(compiler, "--print-target")


def build(shuttle, compiler, target, stdlib=None, runtime_dir=None, *, output_dir):
    # Keep Shuttle's project graph, native includes and runtime lookup authoritative.
    starter = compiler or SEED / COMPILER
    manifest = starter.with_name("seed.json")
    if starter.name == COMPILER and manifest.is_file():
        env = seed_environment(json.loads(manifest.read_bytes()))
    else:
        env = os.environ.copy()
    for name in ("CLOTHC", "CLOTH_RUNTIME_DIR", "CLOTH_STDLIB"):
        env.pop(name, None)
    includes = [output(LLVM_CONFIG, "--includedir"), str(Path(output(LLVM_CONFIG, "--prefix")) / "include")]
    if env.get("C_INCLUDE_PATH"):
        includes.append(env["C_INCLUDE_PATH"])
    env["C_INCLUDE_PATH"] = os.pathsep.join(dict.fromkeys(includes))
    env["CLOTH_BOOTSTRAP_TARGET"] = target

    args = [shuttle, "build", "--manifest-path", PROJECT, "--cc", LINKER, "--output-dir", output_dir]
    if compiler:
        args.extend(["--compiler", compiler])
    if stdlib:
        args.extend(["--stdlib", stdlib])
    if runtime_dir:
        args.extend(["--runtime-dir", runtime_dir])

    # Diagnostic paths must be reproducible across checkouts, even when
    # the second stage finds its standard library beside the compiler.
    bundled = stdlib or starter.parent / STDLIB
    env["CLOTH_BOOTSTRAP_SOURCE_PREFIX"] = str(ROOT) + os.sep
    env["CLOTH_BOOTSTRAP_STDLIB_PREFIX"] = str(bundled.resolve()) + os.sep
    built = Path(output(*args, env=env))
    if built.resolve().parent != output_dir.resolve() / target:
        raise ValueError(f"Shuttle returned a compiler outside the stage output directory: {built}")
    return built


def write_package(stage, metadata, directory):
    label = f"cloth-seed-{metadata['target']}-llvm{metadata['llvm']}-{metadata['revision'][:12]}"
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


@contextmanager
def staged_compiler(shuttle, compiler, target, stage, number=None):
    # Shuttle releases its publication lock before returning the path. Give
    # each invocation its own output tree, then stage the driver beside its libraries.
    libraries = (stage / STDLIB, stage / "lib/cloth") if number == 1 else ()
    with tempfile.NamedTemporaryFile(dir=stage, suffix=Path(COMPILER).suffix, delete=False) as tmp:
        saved = Path(tmp.name)
    try:
        with tempfile.TemporaryDirectory(dir=stage) as directory:
            start = time.perf_counter()
            built = build(shuttle, compiler, target, *libraries, output_dir=Path(directory))
            if number is not None:
                print(f"Built stage {number} in {time.perf_counter() - start:.2f}s", flush=True)
            shutil.copy2(built, saved)
        if output(saved, "--print-target") != target:
            raise ValueError(f"rebuilt compiler does not target {target}")
        yield saved
    finally:
        saved.unlink(missing_ok=True)


def verify_stages(shuttle, saved, target):
    # A release seed can emit different code for the compiler's own sources.
    # Allow one transition, then require two consecutive identical builds.
    expected = digest(saved)
    for number in (2, 3):
        print(f"Rebuilding with stage {number - 1} and its bundled libraries", flush=True)
        with staged_compiler(shuttle, saved, target, saved.parent, number) as candidate:
            checksum = digest(candidate)
            if digest(saved) != expected:
                raise ValueError(f"stage {number - 1} executable changed during rebuild")
            if checksum == expected:
                print(f"Verified {target} stage {number - 1} and stage {number}: {checksum}")
                return
            if number == 3:
                raise ValueError("stage 2 and stage 3 executables differ")
            print("Stage 1 and stage 2 differ. Checking that stage 2 reproduces itself.", flush=True)
            # macOS caches code signatures by file. Replace the executable
            # instead of writing over the file that just ran.
            candidate.replace(saved)
            expected = checksum


def build_stages(shuttle, compiler, target, stage, *, name=COMPILER, single_stage=False):
    print(f"Building stage 1 with {compiler or SEED / COMPILER}", flush=True)
    with staged_compiler(shuttle, compiler, target, stage, 1) as saved:
        if not single_stage:
            verify_stages(shuttle, saved, target)
        saved.replace(stage / name)


def rebuild(args):
    stage = args.output.resolve()
    if stage == SEED.resolve():
        raise ValueError("rebuild output must be separate from the installed seed")
    compiler = args.compiler.resolve() if args.compiler else None
    target = seed_target(compiler)
    # The C toolchain's triple can differ from the release compiler's triple.
    archive = stage / runtime(target)
    if archive != args.runtime.resolve():
        archive.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(args.runtime, archive)
    build_stages(args.shuttle, compiler, target, stage, name=DRIVER, single_stage=args.single_stage)
    print(f"Built {stage / DRIVER}")


def package(args):
    compiler = args.compiler.resolve() if args.compiler else None
    target = seed_target(compiler)
    runtime_path = runtime(target)
    stdlib = PROJECT / "Stdlib/StandardLibrary/src"
    metadata = {
        "format": 1,
        "revision": output("git", "-C", ROOT, "rev-parse", "HEAD"),
        "host": host(),
        "target": target,
        "llvm": LLVM_VERSION,
        "clang": LLVM_VERSION,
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

        build_stages(args.shuttle, compiler, target, stage)
        metadata["version"] = output(stage / COMPILER, "--version")
        require_seed_version(metadata["version"])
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
        require_seed_version(metadata.get("version"))
        check_seed_sdk(metadata)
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
    require_seed_version(metadata["version"])
    if metadata["host"] != host():
        raise ValueError(f"seed is for {metadata['host']}, this host is {host()}")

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


def smoke_test(stage, metadata, work, env):
    compiler = stage / COMPILER
    target = metadata["target"]
    if (output(compiler, "--print-target", cwd=work) != target
            or output(compiler, "--version", cwd=work) != metadata["version"]):
        raise ValueError("seed compiler does not match its manifest")
    # An unrelated working directory and no --stdlib exercise installed library discovery.
    sample = 'using std::console; pub fn main() { std::println("Cloth seed"); }\n'
    (work / "main.co").write_text(sample, encoding="utf-8")
    subprocess.run([compiler, "--kind", "executable", "--src", "main.co", "--emit-object", "main.o"],
                   check=True, cwd=work, env=env)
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
            check_toolchain()
            env = seed_environment(metadata)
            with tempfile.TemporaryDirectory() as work:
                smoke_test(stage, metadata, Path(work), env)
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


def read_release_manifest(path):
    release = json.loads(path.read_bytes())
    if not isinstance(release, dict) or not isinstance(release.get("hosts"), dict):
        raise ValueError(f"invalid manifest in {path}")
    release_tag(release.get("tag"))
    revision = release.get("revision")
    if not isinstance(revision, str) or not re.fullmatch(r"[0-9a-f]{40}", revision):
        raise ValueError(f"invalid release revision in {path}")
    return release


def latest_release(directory):
    request = Request(LATEST)
    if token := os.environ.get("GITHUB_TOKEN"):
        request.add_unredirected_header("Authorization", f"Bearer {token}")
    with urlopen(request, timeout=60) as response:
        latest = json.load(response)

    tag = release_tag(latest["tag_name"])
    path = directory / "seeds.json"
    bundle = directory / "seeds.json.sigstore.json"
    download(tag, path.name, path)
    download(tag, bundle.name, bundle)
    release = read_release_manifest(path)
    if release["tag"] != tag:
        raise ValueError(f"invalid manifest for release {tag}")
    # Require the exact workflow and source commit before trusting any hashes.
    try:
        subprocess.run(["gh", "attestation", "verify", path, "--bundle", bundle,
                        "--repo", REPOSITORY, "--signer-workflow", WORKFLOW,
                        "--source-ref", "refs/heads/master", "--source-digest", release["revision"],
                        "--deny-self-hosted-runners"], check=True)
    except FileNotFoundError as error:
        raise ValueError("install GitHub CLI (gh) to verify the release attestation") from error
    except subprocess.CalledProcessError as error:
        raise ValueError(f"failed to verify seed manifest attestation for {tag}") from error
    return release


def current_seed(dest, release, checksum):
    if dest.is_symlink() or not (dest / COMPILER).is_file() or not (dest / "seed.json").is_file():
        raise ValueError(f"cannot update unrecognized seed directory: {dest}")
    marker = dest / "release.sha256"
    if not marker.is_file():
        raise ValueError(f"move the locally installed seed aside before updating: {dest}")
    installed = json.loads((dest / "seed.json").read_bytes())
    if installed["revision"] != release["revision"] or marker.read_text().strip() != checksum:
        return False
    # An old installation must still be upgradable to a newer release.
    require_seed_version(installed.get("version"))
    return True


def fetch(args):
    if args.archive and not args.manifest:
        raise ValueError("--archive requires --manifest")
    if args.manifest and not args.archive:
        raise ValueError("--manifest requires --archive")
    update = args.update and args.destination.exists()
    dest = args.destination.absolute() if update else destination(args.destination)
    with tempfile.TemporaryDirectory() as tmp:
        directory = Path(tmp)
        asset = args.archive
        if asset is None:
            release = latest_release(directory)
        else:
            release = read_release_manifest(args.manifest)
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
    target = seed_target()
    expected = digest(compiler)
    # Leave compiler selection to bootstrap-seed in build.k, just as on a fresh checkout.
    with staged_compiler(args.shuttle, None, target, SEED.parent) as saved:
        if digest(saved) != expected or digest(compiler) != expected:
            raise ValueError("the installed seed and rebuild differ")
    print(f"Verified {target} rebuild: {expected}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    pack = commands.add_parser("package", help="bootstrap and package a byte-for-byte reproducible compiler")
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
    fetcher = commands.add_parser("fetch", help="install the latest release seed or a verified offline release")
    fetcher.add_argument("--archive", type=Path, help="offline release ZIP (requires --manifest)")
    fetcher.add_argument("--manifest", type=Path, help="trusted seeds.json for the release (requires --archive)")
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
