#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Build or install a self-hosted Cloth compiler for the current host."""

import argparse
from contextlib import contextmanager
import hashlib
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
from urllib.request import urlopen
import zipfile


TOOLS = Path(__file__).resolve().parent
PROJECT = TOOLS.parent
ROOT = PROJECT.parent
SEED = PROJECT / "build/self-host"
RELEASE = TOOLS / "seeds.json"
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
    args = [shuttle, "build", "--manifest-path", PROJECT, "--cc", LINKER]
    if compiler:
        args.extend(["--compiler", compiler])
    if stdlib:
        args.extend(["--stdlib", stdlib])
    if runtime_dir:
        args.extend(["--runtime-dir", runtime_dir])
    built = Path(output(*args, env=env))
    if output(built, "--print-target") != target:
        raise ValueError(f"rebuilt compiler does not target {target}")
    return built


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


def install_archive(dest, archive, sha256, revision=None):
    with checked_zip(archive, sha256) as bundle:
        dest.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=dest.parent) as tmp:
            stage = Path(tmp) / "seed"
            metadata = unpack(bundle, stage)
            if revision and metadata["revision"] != revision:
                raise ValueError(f"seed does not match pinned revision {revision}")
            with tempfile.TemporaryDirectory() as work:
                smoke_test(stage, metadata, Path(work))
            stage.rename(dest)
    print(f"Installed {metadata['version']} for {metadata['target']} at {dest}")


def install(args):
    install_archive(destination(args.destination), args.archive, args.sha256)


def fetch(args):
    dest = destination(args.destination)
    release = json.loads(RELEASE.read_text(encoding="utf-8"))
    pin = release["hosts"].get(host())
    if not pin:
        raise ValueError(f"no pinned seed for {host()} in {RELEASE}")
    with tempfile.TemporaryDirectory() as tmp:
        asset = args.archive
        if asset is None:
            url = f"https://github.com/iso2t/Cloth/releases/download/{release['tag']}/{pin['asset']}"
            print(f"Fetching {url}", flush=True)
            asset = Path(tmp) / pin["asset"]
            with urlopen(url, timeout=60) as response, asset.open("xb") as out:
                shutil.copyfileobj(response, out)

        # The release assets are Actions ZIPs. Trust the pins in this checkout,
        # including the inner digest, independently of the bundled checksum file.
        archive = Path(tmp) / "seed.zip"
        name = pin["seed"]
        with checked_zip(asset, pin["sha256"]) as bundle:
            if sorted(bundle.namelist()) != [name, name + ".sha256"]:
                raise ValueError(f"unexpected release asset contents for {name}")
            with bundle.open(name) as source, archive.open("xb") as out:
                shutil.copyfileobj(source, out)
        install_archive(dest, archive, pin["seed_sha256"], release["revision"])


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
    fetcher = commands.add_parser("fetch", help="download and install the pinned release seed for this host")
    fetcher.add_argument("--archive", type=Path, help="use a local copy of the outer release ZIP")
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
