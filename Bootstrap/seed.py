#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Build or install a self-hosted Cloth compiler for the current host."""

import argparse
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
import zipfile


PROJECT = Path(__file__).resolve().parent
ROOT = PROJECT.parent
SEED = PROJECT / "build/self-host"
COMPILER = "Bootstrap.exe" if os.name == "nt" else "Bootstrap"
LINKER = PROJECT / ("llvm-link.cmd" if os.name == "nt" else "llvm-link")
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


def build(shuttle, compiler, target, stdlib=None):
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
    built = Path(output(*args, env=env))
    if output(built, "--print-target") != target:
        raise ValueError(f"rebuilt compiler does not target {target}")
    return built


def write_package(stage, metadata, directory):
    label = f"cloth-seed-{metadata['target']}-llvm{metadata['llvm'].split('.')[0]}-{metadata['revision'][:12]}"
    archive = directory / (label + ".zip")
    paths = {path.relative_to(stage).as_posix(): path for path in stage.rglob("*") if path.is_file()}
    paths.update({name: ROOT / name for name in LICENSES})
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


def package(args):
    compiler = args.compiler.resolve() if args.compiler else SEED / COMPILER
    target = output(compiler, "--print-target")
    runtime_path = runtime(target)
    stdlib = ROOT / "Stdlib/StandardLibrary/src"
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
        shutil.copyfile(compiler.parent / runtime_path, stage / runtime_path)
        for source in stdlib.rglob("*"):
            if source.suffix not in (".co", ".clib") or not source.is_file():
                continue
            dest = stage / STDLIB / source.relative_to(stdlib)
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(source, dest)

        print(f"Building stage 1 with {compiler}", flush=True)
        first = build(args.shuttle, compiler if args.compiler else None, target, stdlib)
        shutil.copy2(first, stage / COMPILER)
        print("Rebuilding with stage 1 and its bundled libraries", flush=True)
        second = build(args.shuttle, stage / COMPILER, target)
        if digest(stage / COMPILER) != digest(second):
            raise ValueError("stage 1 and stage 2 executables differ")
        shutil.copy2(second, stage / COMPILER)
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


def install(args):
    dest = args.destination.absolute()
    if dest.exists() or dest.is_symlink():
        raise ValueError(f"seed destination already exists: {dest}")
    # Check the trusted digest before interpreting or executing anything in the archive.
    with args.archive.open("rb") as source:
        if hashlib.file_digest(source, "sha256").hexdigest() != args.sha256.lower():
            raise ValueError(f"SHA-256 mismatch for {args.archive}")
        dest.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=dest.parent) as tmp:
            stage = Path(tmp) / "seed"
            with zipfile.ZipFile(source) as bundle:
                metadata = unpack(bundle, stage)
            with tempfile.TemporaryDirectory() as work:
                smoke_test(stage, metadata, Path(work))
            stage.rename(dest)
    print(f"Installed {metadata['version']} for {metadata['target']} at {dest}")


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
    pack.add_argument("--shuttle", default="shuttle")
    pack.add_argument("--output", type=Path, default=PROJECT / "build/seeds")
    pack.set_defaults(action=package)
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
