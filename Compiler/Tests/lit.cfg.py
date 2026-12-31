# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

import os
import shlex
import shutil
import subprocess
import sys
from pathlib import Path

import lit.formats


def tool_path(path):
    return shlex.quote(Path(path).as_posix())


def tool_command(path, args):
    return shlex.join([Path(path).as_posix(), *args])


suite = Path(__file__).resolve().parent
params = lit_config.params
config.name = "Cloth"
bootstrap_timeout = params.get("bootstrap_timeout")
if bootstrap_timeout is not None:
    if not bootstrap_timeout.isdecimal() or int(bootstrap_timeout) == 0:
        lit_config.fatal("bootstrap_timeout must be a positive number of seconds.")

    # Worker processes must be able to import the test format by name.
    sys.path.insert(0, str(suite / "Support"))
    from cloth_lit import ClothShTest

    config.test_format = ClothShTest(int(bootstrap_timeout))
else:
    config.test_format = lit.formats.ShTest(execute_external=False)
config.suffixes = [".co", ".clib", ".test"]
config.excludes = ["Inputs", "Support"]
config.test_source_root = str(suite)

if not all(key in params for key in ("exec_root", "cloth", "filecheck", "runtime")):
    lit_config.fatal("Run the suite from the repository root with 'make test' or 'mingw32-make test'.")
if "case" in params:
    case = Path(params["case"])
    if any(part in config.excludes for part in case.parts):
        lit_config.fatal(f"{case} is test support data. Select the fixture containing the RUN lines.")
    if case.name.startswith(".") or case.suffix not in config.suffixes:
        lit_config.fatal(f"Select a .co, .clib, or .test fixture. Received {case}.")

config.test_exec_root = params["exec_root"]
config.available_features.add(sys.platform)
if "CLOTH_CLANG" in os.environ:
    config.environment["CLOTH_CLANG"] = os.environ["CLOTH_CLANG"]
    config.available_features.add("clang")
elif shutil.which("clang"):
    config.available_features.add("clang")
if os.environ.get("CLOTH_SANITIZERS") == "1":
    config.available_features.add("sanitizers")
# Match the runtime selected by Make, independently of Python's architecture.
compiler = params["cloth"]
runtime_bits = os.environ.get("CLOTH_TEST_TARGET_BITS")
target_args = ["--target-bits", runtime_bits] if runtime_bits else []
native_triple = subprocess.check_output([compiler, "--print-target", *target_args], text=True).strip()
if "CLOTH_TEST_LLVM_LIBS" in os.environ:
    config.available_features.add("llvm-c")
    config.substitutions.extend([
        ("%llvm_includes", os.environ["CLOTH_TEST_LLVM_INCLUDES"]),
        ("%llvm_linker", os.environ["CLOTH_TEST_LLVM_LINKER"]),
        ("%llvm_libs", os.environ["CLOTH_TEST_LLVM_LIBS"]),
    ])
machine = native_triple.split("-", 1)[0]
if machine in {"amd64", "x86_64", "x86", "i386", "i486", "i586", "i686"}:
    config.available_features.add("x86")
elif machine in {"aarch64", "arm64"}:
    config.available_features.add("aarch64")

native_bits = None
for bits in (32, 64):
    target = subprocess.run([compiler, "--print-target", "--target-bits", str(bits)], capture_output=True, text=True)
    if target.returncode == 0:
        config.available_features.add(f"target-{bits}")
        config.substitutions.append((f"%triple_{bits}", target.stdout.strip()))
        if target.stdout.strip() == native_triple:
            native_bits = bits
        elif not runtime_bits:
            config.available_features.add("cross-target")
            config.substitutions.append(("%cross_bits", str(bits)))
if native_bits is None:
    lit_config.fatal(f"Neither pointer width matches the compiler's native target '{native_triple}'.")
config.available_features.add(f"native-{native_bits}")
# Assembly has no target metadata, and Clang overrides the triple in LLVM IR.
mc_args = [f"--triple={native_triple}"] if runtime_bits else []
clang_args = [f"--target={native_triple}"] if runtime_bits else []
config.substitutions.extend([
    ("%python", tool_path(sys.executable)),
    # Match the longer name first. Only a command can include target flags.
    ("%cloth_path", tool_path(compiler)),
    ("%target_args", shlex.join(target_args)),
    ("%cloth", tool_command(compiler, target_args)),
    ("%filecheck", tool_path(params["filecheck"])),
    ("%llvm_readobj", tool_path(params.get("readobj", "llvm-readobj"))),
    ("%llvm_mc", tool_command(params.get("llvm_mc", "llvm-mc"), mc_args)),
    ("%clang", tool_command(os.environ.get("CLOTH_CLANG", "clang"), clang_args)),
    ("%llvm_as", tool_path(params.get("llvm_as", "llvm-as"))),
    ("%llc", tool_path(params.get("llc", "llc"))),
    ("%cc", params.get("cc", "gcc" if sys.platform == "win32" else "cc")),
    ("%stdlib", tool_path(suite.parent / "Stdlib/StandardLibrary/src")),
    ("%rt_archive", tool_path(params["runtime"])),
    ("%runtime", "-I " + tool_path(suite.parent / "Runtime/include") + " " + tool_path(params["runtime"]) + (
        " -lshell32" if sys.platform == "win32" else "")),
    ("%host_os", sys.platform),
    ("%native_triple", native_triple),
    ("%native_bits", str(native_bits)),
    ("%expect_exit", tool_path(sys.executable) + " " + tool_path(suite / "Support" / "expect_exit.py")),
])
