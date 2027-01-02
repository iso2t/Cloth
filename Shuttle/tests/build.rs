// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

use std::env;
use std::fs;
use std::io::Write;
use std::path::{Path, PathBuf};
use std::process::{Command, Output, Stdio};

const API: &str = include_str!("../../Compiler/Tests/Frontend/Driver/Inputs/native-library/api.co");
const MAIN: &str = include_str!("../../Compiler/Tests/Frontend/Driver/Inputs/native-library/main.co");
const OFFSETS: &str = include_str!("../../Compiler/Tests/Frontend/Driver/Inputs/native-library/offsets.co");
const COLLECTIONS: &str = include_str!("../../Compiler/Tests/Frontend/Driver/Inputs/stdlib-collections.co");

struct Directory(PathBuf);

impl Directory {
    fn new(name: &str) -> Self {
        for attempt in 0.. {
            let path = Path::new(env!("CARGO_TARGET_TMPDIR"))
                .join(format!("{name} {} {attempt}", std::process::id()));
            match fs::create_dir(&path) {
                Ok(()) => return Self(path),
                Err(error) if error.kind() == std::io::ErrorKind::AlreadyExists => continue,
                Err(error) => panic!("{error}"),
            }
        }
        unreachable!()
    }
}

impl Drop for Directory {
    fn drop(&mut self) {
        fs::remove_dir_all(&self.0).unwrap();
    }
}

fn write(root: &Path, relative: &str, contents: &str) {
    let path = root.join(relative);
    fs::create_dir_all(path.parent().unwrap()).unwrap();
    fs::write(path, contents).unwrap();
}

fn init(dir: &Path, args: &[&str]) -> Output {
    Command::new(env!("CARGO_BIN_EXE_shuttle"))
        .current_dir(dir)
        .arg("init")
        .args(args)
        .output()
        .unwrap()
}

fn success(output: Output) {
    assert!(
        output.status.success(),
        "{}",
        String::from_utf8_lossy(&output.stderr)
    );
}

fn compiler_path() -> PathBuf {
    let repo = Path::new(env!("CARGO_MANIFEST_DIR")).parent().unwrap();
    env::var_os("CLOTHC").map(PathBuf::from).unwrap_or_else(|| {
        repo.join("build")
            .join(if cfg!(windows) { "cloth.exe" } else { "cloth" })
    })
}

fn shuttle(dir: &Path, subcommand: &str) -> Command {
    let mut command = Command::new(env!("CARGO_BIN_EXE_shuttle"));
    command
        .current_dir(dir)
        .arg(subcommand)
        .arg("--compiler")
        .arg(compiler_path());
    if let Ok(bits) = env::var("SHUTTLE_TEST_TARGET_BITS") {
        command.args(["--target-bits", &bits]);
    }
    command
}

fn build(dir: &Path) -> Command {
    shuttle(dir, "build")
}

fn artifact(command: &mut Command) -> PathBuf {
    let output = command.output().unwrap();
    assert!(
        output.status.success(),
        "{}",
        String::from_utf8_lossy(&output.stderr)
    );
    let path = PathBuf::from(std::str::from_utf8(&output.stdout).unwrap().trim());
    assert!(path.is_file(), "{}", path.display());
    path
}

fn failure(output: Output, expected: &str) {
    assert!(!output.status.success());
    let error = String::from_utf8_lossy(&output.stderr);
    assert!(error.contains(expected), "{error}");
}

fn run(path: &Path, code: i32, stdout: &str) {
    assert_output(Command::new(path).output().unwrap(), code, stdout, "");
}

fn assert_run(output: Output, code: i32, stdout: &str) {
    assert_output(
        output,
        code,
        stdout,
        &format!("Process finished with exit code: {code}\n"),
    );
}

fn assert_output(output: Output, code: i32, stdout: &str, stderr: &str) {
    assert_eq!(
        output.status.code(),
        Some(code),
        "{}",
        String::from_utf8_lossy(&output.stderr)
    );
    assert_eq!(
        String::from_utf8(output.stdout)
            .unwrap()
            .replace("\r\n", "\n"),
        stdout
    );
    assert_eq!(
        String::from_utf8(output.stderr)
            .unwrap()
            .replace("\r\n", "\n"),
        stderr
    );
}

#[test]
fn missing_command_shows_the_same_guide_as_the_help_flags() {
    let shuttle = |args: &[&str]| {
        Command::new(env!("CARGO_BIN_EXE_shuttle"))
            .args(args)
            .output()
            .unwrap()
    };
    let requested = shuttle(&["--help"]);
    assert!(requested.status.success());
    assert!(requested.stderr.is_empty());
    let help = std::str::from_utf8(&requested.stdout).unwrap();
    for heading in ["Usage", "Examples", "Project options", "Toolchain options"] {
        assert!(help.lines().any(|line| line == heading), "{help}");
    }
    assert!(help.contains("shuttle build arithmetic-lib"));
    assert!(help.contains("shuttle init --module NAME"));
    assert!(help.contains("shuttle run [PATH]"));

    let missing = shuttle(&[]);
    assert!(missing.stdout.is_empty());
    failure(missing, help);

    for args in [
        &["-h"][..],
        &["init", "--help"],
        &["run", "--help"],
        &["build", "--help"],
        &["build", "arithmetic-lib", "-h"],
    ] {
        let output = shuttle(args);
        assert!(output.status.success());
        assert!(output.stderr.is_empty());
        assert_eq!(output.stdout, requested.stdout);
    }
}

#[test]
fn init_creates_a_runnable_project_and_an_importable_module() {
    let work = Directory::new("init");
    let root = work.0.join("hello π");
    success(init(&work.0, &["hello π"]));
    run(&artifact(&mut build(&root)), 0, "Hello, world!\n");

    success(init(&root.join("src"), &["--module", "Arithmetic"]));
    let manifest = fs::read_to_string(root.join("build.k")).unwrap();
    assert!(manifest.contains("include \"Arithmetic\""));
    let consumer = manifest.replace(
        "entry=\"src/main.co\"",
        "entry=\"src/main.co\" {\n        uses \"Arithmetic\"\n    }",
    );
    write(&root, "build.k", &consumer);
    write(
        &root,
        "src/main.co",
        "using Arithmetic : answer;\npub fn<int> main() = answer();\n",
    );
    run(&artifact(&mut build(&root)), 42, "");
}

#[test]
fn init_preserves_existing_files_and_requires_a_project_for_modules() {
    let work = Directory::new("init existing");
    failure(init(&work.0, &["--module", "Math"]), "no build.k");
    failure(init(&work.0, &["--module"]), "requires a module name");
    failure(init(&work.0, &["one", "two"]), "accepts one");
    failure(init(&work.0, &["--unknown"]), "unexpected init option");
    assert_eq!(fs::read_dir(&work.0).unwrap().count(), 0);

    write(&work.0, "src/main.co", "user source");
    failure(init(&work.0, &[]), "main.co");
    assert_eq!(
        fs::read_to_string(work.0.join("src/main.co")).unwrap(),
        "user source"
    );
    assert!(!work.0.join("build.k").exists());

    let app = work.0.join("existing app");
    write(&app, "src/other.co", "user source");
    success(init(&app, &[]));
    assert_eq!(
        fs::read_to_string(app.join("src/other.co")).unwrap(),
        "user source"
    );
    let manifest = fs::read_to_string(app.join("build.k")).unwrap();
    failure(init(&app, &[]), "build.k already exists");
    for name in ["bad-name", "../escape", "fn", "_"] {
        failure(
            init(&app, &["--module", name]),
            "must be a Cloth identifier",
        );
    }
    write(&app, "Existing/module.k", "user manifest");
    failure(init(&app, &["--module", "Existing"]), "Existing");
    assert_eq!(
        fs::read_to_string(app.join("Existing/module.k")).unwrap(),
        "user manifest"
    );
    assert_eq!(fs::read_to_string(app.join("build.k")).unwrap(), manifest);
    assert!(!work.0.join("escape").exists());

    let invalid = "project \"broken\" { unknown \"value\" }\n";
    write(&app, "build.k", invalid);
    failure(init(&app, &["--module", "Math"]), "unknown project node");
    assert_eq!(fs::read_to_string(app.join("build.k")).unwrap(), invalid);
    assert!(!app.join("Math").exists());
}

#[test]
fn module_init_preserves_kdl_and_checks_existing_providers() {
    let work = Directory::new("module registration");
    let root = &work.0;
    write(root, "src/api.co", "pub fn<int> value() = 0;\n");
    write(
        root,
        "Alias/module.k",
        "module \"Café\" api=\"src/api.co\"\n",
    );
    write(root, "Alias/src/api.co", "pub fn<int> value() = 1;\n");
    let before = concat!(
        "// Project {header}\r\nproject tools {\r\n",
        "\t// Keep this comment with the first target.\r\n",
        "\ttarget library name=\"first\" module=\"Exported\" entry=\"src/api.co\"\r\n",
        "\ttarget library name=\"second\" module=\"Other\" entry=\"src/api.co\"\r\n",
        "\tdependency \"Foreign\" path=\"../foreign\"\r\n",
        "\tinclude \"Alias\"\r\n}\r\n// trailing }\r\n",
    );
    write(root, "build.k", before);
    for name in ["Cafe\u{301}", "Exported", "Foreign"] {
        failure(init(root, &["--module", name]), "already in use");
        assert!(!root.join(name).exists());
    }
    success(init(root, &["--module", "Math"]));
    let registered = before.replacen("tools {\r\n", "tools {\r\n\tinclude \"Math\"\r\n", 1);
    assert_eq!(
        fs::read_to_string(root.join("build.k")).unwrap(),
        registered
    );
    write(root, "Math/src/api.co", "user edits");
    failure(init(root, &["--module", "Math"]), "already in use");
    assert_eq!(
        fs::read_to_string(root.join("Math/src/api.co")).unwrap(),
        "user edits"
    );
    assert_eq!(
        fs::read_to_string(root.join("build.k")).unwrap(),
        registered
    );

    let inline = "project tools { target library module=\"Other\" entry=\"src/api.co\" } // }";
    write(root, "build.k", inline);
    success(init(root, &["--module", "Ω"]));
    let registered = fs::read_to_string(root.join("build.k")).unwrap();
    assert_eq!(registered, inline.replacen("{", "{ include \"Ω\";", 1));
    artifact(&mut build(root));
}

#[test]
fn module_init_recovers_from_an_abandoned_manifest_draft() {
    let work = Directory::new("interrupted init");
    let root = &work.0;
    success(init(root, &[]));
    let original = fs::read_to_string(root.join("build.k")).unwrap();
    for (name, abandoned) in [("Math", ""), ("Text", "project stale {")] {
        write(root, ".build.k.shuttle-init", abandoned);
        success(init(&root.join("src"), &["--module", name]));
        assert!(root.join(name).join("module.k").is_file());
        assert!(!root.join(".build.k.shuttle-init").exists());
    }
    let expected = original.replacen('{', "{\n    include \"Text\"\n    include \"Math\"", 1);
    assert_eq!(fs::read_to_string(root.join("build.k")).unwrap(), expected);
}

#[test]
fn module_init_recovers_a_partial_scaffold_from_an_older_writer() {
    let work = Directory::new("legacy interrupted init");
    let root = &work.0;
    success(init(root, &[]));
    let manifest = root.join("build.k");
    let original = fs::read_to_string(&manifest).unwrap();
    let draft = original.replacen('{', "{\n    include \"Math\"", 1);
    write(root, ".build.k.shuttle-init", &draft);
    write(root, "Math/src/api.co", "user source");
    success(init(root, &["--module", "Text"]));
    let before = fs::read(&manifest).unwrap();
    failure(
        init(root, &["--module", "Math"]),
        "conflicts with the interrupted module",
    );
    assert_eq!(fs::read(&manifest).unwrap(), before);
    assert_eq!(
        fs::read(root.join("Math/src/api.co")).unwrap(),
        b"user source"
    );
    assert!(!root.join("Math/module.k").exists());

    write(root, "Math/src/api.co", "pub fn<int> ans");
    success(init(root, &["--module", "Math"]));
    assert!(!root.join(".build.k.shuttle-init").exists());
    assert_eq!(
        fs::read_to_string(&manifest).unwrap(),
        original.replacen('{', "{\n    include \"Math\"\n    include \"Text\"", 1)
    );
    assert_eq!(
        fs::read(root.join("Math/src/api.co")).unwrap(),
        fs::read(root.join("Text/src/api.co")).unwrap()
    );
    assert_eq!(
        fs::read_to_string(root.join("Math/module.k")).unwrap(),
        "module \"Math\" api=\"src/api.co\"\n"
    );
}

#[test]
fn module_init_finishes_a_pending_include_using_the_current_manifest() {
    let work = Directory::new("pending include");
    let root = &work.0;
    success(init(root, &[]));
    let manifest = root.join("build.k");
    let original = fs::read(&manifest).unwrap();
    success(init(root, &["--module", "Math"]));

    // Recreate the state after the scaffold rename and before the manifest rename.
    let pending = root.join("Math/.shuttle-pending-include.k");
    fs::rename(&manifest, &pending).unwrap();
    fs::write(&manifest, original).unwrap();
    write(root, "Math/src/api.co", "pub fn<int> answer() = 7;\n");
    success(init(root, &["--module", "Text"]));
    success(init(root, &["--module", "Math"]));
    let registered = fs::read_to_string(&manifest).unwrap();
    for name in ["Math", "Text"] {
        assert_eq!(
            registered.matches(&format!("include \"{name}\"")).count(),
            1
        );
    }
    assert!(!pending.exists());
    assert_eq!(
        fs::read_to_string(root.join("Math/src/api.co")).unwrap(),
        "pub fn<int> answer() = 7;\n"
    );
}

#[test]
fn concurrent_module_additions_preserve_each_registration() {
    let work = Directory::new("concurrent init");
    let root = &work.0;
    success(init(root, &[]));
    let names = ["Left", "Right", "Middle"];
    let ready = std::sync::Barrier::new(names.len());
    std::thread::scope(|scope| {
        for name in names {
            let ready = &ready;
            scope.spawn(move || {
                ready.wait();
                success(init(root, &["--module", name]));
            });
        }
    });
    let manifest = fs::read_to_string(root.join("build.k")).unwrap();
    for name in names {
        assert_eq!(manifest.matches(&format!("include \"{name}\"")).count(), 1);
        assert!(root.join(name).join("module.k").is_file());
    }
}

#[test]
fn build_finds_the_nearest_project_unless_given_a_manifest_path() {
    let work = Directory::new("build discovery");
    let outer = work.0.join("outer");
    success(init(&work.0, &["outer"]));
    success(init(&outer, &["inner"]));
    let nested = outer.join("inner/src/nested");
    fs::create_dir(&nested).unwrap();

    let nearest = artifact(&mut build(&nested));
    assert_eq!(nearest.file_stem().unwrap(), "inner");
    for path in ["../../..", "../../../build.k"] {
        let selected = artifact(build(&nested).args(["--manifest-path", path]));
        assert_eq!(selected.file_stem().unwrap(), "outer");
    }

    failure(
        build(&nested)
            .args(["--manifest-path", "."])
            .output()
            .unwrap(),
        "build.k",
    );
    failure(build(&work.0).output().unwrap(), "no build.k");
}

#[test]
fn bootstrap_seed_is_selected_by_the_root_project_only() {
    let work = Directory::new("compiler seed");
    let root = &work.0;
    write(
        root,
        "build.k",
        r#"project Compiler {
            bootstrap-seed "build/self-host/Compiler"
            dependency Support path="support"
            target library entry="src/api.co" { uses Support }
        }"#,
    );
    write(
        root,
        "src/api.co",
        "using Support: answer; pub fn<int> test() = answer();",
    );
    write(
        root,
        "support/build.k",
        r#"project Support {
            bootstrap-seed "missing"
            target library entry="src/api.co"
        }"#,
    );
    write(root, "support/src/api.co", "pub fn<int> answer() = 42;");

    let build = || {
        let mut command = Command::new(env!("CARGO_BIN_EXE_shuttle"));
        command
            .current_dir(root.join("src"))
            .arg("build")
            .env_remove("CLOTHC");
        command
    };
    failure(build().output().unwrap(), "missing bootstrap seed");
    let compiler = compiler_path();
    let expected = artifact(build().env("CLOTHC", &compiler));
    let overridden = artifact(
        build()
            .env("CLOTHC", "./missing")
            .arg("--compiler")
            .arg(&compiler),
    );
    assert_eq!(expected, overridden);

    let seed = root
        .join("build/self-host/Compiler")
        .with_extension(env::consts::EXE_EXTENSION);
    fs::create_dir_all(seed.parent().unwrap()).unwrap();
    fs::copy(&compiler, &seed).unwrap();
    let original = fs::read(&expected).unwrap();
    // Resolve the seed relative to build.k, even when invoked from src/.
    let rebuilt = artifact(&mut build());
    assert_eq!(original, fs::read(rebuilt).unwrap());
    failure(
        build().env("CLOTHC", "./missing").output().unwrap(),
        "cannot find Cloth compiler",
    );
}

#[cfg(unix)]
#[test]
fn run_rejects_a_seed_outside_the_project_or_in_the_publish_location() {
    use std::os::unix::fs::{PermissionsExt, symlink};

    let work = Directory::new("seed location");
    let project = work.0.join("app");
    write(&project, "src/main.co", "pub fn<int> main() = 0;");
    write(
        &project,
        "build.k",
        r#"project app {
            bootstrap-seed "seed"
            target executable entry="src/main.co"
        }"#,
    );
    let run = || {
        Command::new(env!("CARGO_BIN_EXE_shuttle"))
            .current_dir(&work.0)
            .args(["run", "app"])
            .env_remove("CLOTHC")
            .output()
            .unwrap()
    };
    let seed = project.join("seed");
    symlink(env!("CARGO_BIN_EXE_shuttle"), &seed).unwrap();
    failure(run(), "resolves outside the project");
    fs::remove_file(&seed).unwrap();

    write(
        &project,
        "build/seed-test/app",
        "#!/bin/sh\necho seed-test\n",
    );
    let artifact = project.join("build/seed-test/app");
    fs::set_permissions(&artifact, fs::Permissions::from_mode(0o755)).unwrap();
    symlink(&artifact, &seed).unwrap();
    let original = fs::read(&artifact).unwrap();
    failure(run(), "output would overwrite a project input");
    assert_eq!(original, fs::read(artifact).unwrap());
}

#[test]
fn run_reports_explicit_exits_after_the_programs_diagnostics() {
    let work = Directory::new("exit status");
    let app = &work.0;
    write(
        app,
        "build.k",
        r#"project status { target executable entry="src/main.co" }"#,
    );
    write(
        app,
        "src/main.co",
        r#"using std::system;
pub fn main(string[] args) {
    if (args::size == 0) std::exit(0, "done");
    std::exit(263, "reason");
}"#,
    );
    let program = artifact(&mut build(app));
    run(&program, 0, "done");
    assert_run(shuttle(app, "run").output().unwrap(), 0, "done");

    let code = if cfg!(unix) { 7 } else { 263 };
    let direct = Command::new(program).arg("fail").output().unwrap();
    let diagnostic = String::from_utf8(direct.stderr)
        .unwrap()
        .replace("\r\n", "\n");
    assert!(diagnostic.starts_with("[C5000] Error: std::exit requested status 263\n"));
    assert!(!diagnostic.contains("Process finished with exit code:"));
    let launched = shuttle(app, "run").args(["--", "fail"]).output().unwrap();
    assert_output(
        launched,
        code,
        "reason",
        &format!("{diagnostic}Process finished with exit code: {code}\n"),
    );
}

#[cfg(unix)]
#[test]
fn run_preserves_signal_termination() {
    use std::os::unix::process::ExitStatusExt;

    if !has_clang() {
        return;
    }
    let work = Directory::new("signaled");
    write(
        &work.0,
        "build.k",
        r#"project signaled { target executable entry="src/main.co" }"#,
    );
    write(
        &work.0,
        "src/main.co",
        r#"interop<C> {
    #include <signal.h>
    static inline void stop(void) { raise(SIGTERM); }
}
fn stop() = interop<C>("stop");
pub fn main() = stop();
"#,
    );
    let output = shuttle(&work.0, "run").output().unwrap();
    assert_eq!(output.status.signal(), Some(libc::SIGTERM), "{output:?}");
    assert!(
        output.stdout.is_empty() && output.stderr.is_empty(),
        "{output:?}"
    );
}

#[test]
fn run_builds_the_whole_project_and_forwards_arguments_and_exit_status() {
    let work = Directory::new("run");
    let root = work.0.join("hello π");
    success(init(&work.0, &["hello π"]));
    assert_run(
        shuttle(&root, "run").output().unwrap(),
        0,
        "Hello, world!\n",
    );
    for module in ["Arithmetic", "Unused"] {
        success(init(&root, &["--module", module]));
    }
    write(
        &root,
        "build.k",
        r#"project "hello π" {
        include "Arithmetic"
        include "Unused"
        target "executable" entry="src/main.co" { uses "Arithmetic" }
        target "library" name="arithmetic-lib" module="Arithmetic"
        target "executable" name="inspect" entry="src/inspect.co"
        output "out"
    }"#,
    );
    write(&root, "asset.txt", "project-relative input");
    write(&root, "src/inspect.co", "pub fn<int> main() = 7;\n");
    write(
        &root,
        "src/main.co",
        r#"using Arithmetic : answer;
using std::console;
using std::files;
using namespace std;
pub fn<int> main(string[] args) {
    def file = File::new("asset.txt");
    if (file.open() != null) return 5;
    if (args::size != 3) return 6;
    println(args[0]);
    println(args[1]);
    println(args[2]);
    return answer();
}
"#,
    );
    let args = ["--", "two words π", "--help", ""];
    let output = shuttle(&root.join("src"), "run")
        .args(args)
        .output()
        .unwrap();
    assert_run(output, 42, "two words π\n--help\n\n");
    let triple = fs::read_dir(root.join("out"))
        .unwrap()
        .map(|entry| entry.unwrap().path())
        .find(|path| path.is_dir())
        .unwrap();
    assert!(triple.join("arithmetic-lib.o").is_file());
    let inspect = triple.join(format!("inspect{}", env::consts::EXE_SUFFIX));
    run(&inspect, 7, "");

    write(&root, "src/inspect.co", "pub fn<int> main() = 8;\n");
    write(
        &root,
        "Unused/src/api.co",
        "pub fn<int> broken() = missing();\n",
    );
    let failed = shuttle(&work.0, "run")
        .arg("hello π")
        .args(args)
        .output()
        .unwrap();
    assert!(failed.stdout.is_empty());
    assert!(!String::from_utf8_lossy(&failed.stderr).contains("Process finished with exit code:"));
    failure(failed, "missing");
    run(&inspect, 7, "");
}

#[test]
fn failed_publication_preserves_every_previous_output() {
    let work = Directory::new("publication");
    let root = &work.0;
    let manifest = r#"project app {
        target executable entry="src/main.co"
        target library name="api" module="Api" entry="src/api.co"
        target executable name="tool" entry="src/tool.co"
    }"#;
    write(root, "build.k", manifest);
    write(root, "src/main.co", "pub fn<int> main() = 7;");
    write(root, "src/api.co", "pub fn<int> value() = 10;");
    write(root, "src/tool.co", "pub fn<int> main() = 11;");
    let app = artifact(&mut build(root));
    assert_run(shuttle(root, "run").output().unwrap(), 7, "");
    let directory = app.parent().unwrap();
    let executable = |name: &str| directory.join(format!("{name}{}", env::consts::EXE_SUFFIX));
    let library = directory.join("api.o");
    let tool = executable("tool");
    let outputs = [&app, &library, &tool];
    let previous = outputs.map(|path| fs::read(path).unwrap());

    write(root, "src/main.co", "pub fn<int> main() = 42;");
    write(root, "src/api.co", "pub fn<int> value() = 20;");
    write(root, "src/tool.co", "pub fn<int> main() = 21;");
    write(
        root,
        "build.k",
        &manifest.replace(
            '}',
            r#"
        target executable name="new" entry="src/main.co"
        target executable name="zz-blocked" entry="src/tool.co"
    }"#,
        ),
    );
    let blocked = executable("zz-blocked");
    fs::create_dir(&blocked).unwrap();
    let sentinel = blocked.join("keep");
    fs::write(&sentinel, "original").unwrap();

    let assert_previous = || {
        for (path, old) in outputs.into_iter().zip(&previous) {
            assert!(
                fs::read(path).unwrap() == *old,
                "{} changed",
                path.display()
            );
        }
        assert!(!executable("new").exists());
    };
    let failed = shuttle(root, "run").output().unwrap();
    assert!(failed.stdout.is_empty());
    failure(failed, "zz-blocked");
    assert_previous();
    assert_eq!(fs::read(&sentinel).unwrap(), b"original");
    run(&app, 7, "");
    run(&tool, 11, "");

    fs::remove_file(sentinel).unwrap();
    fs::remove_dir(&blocked).unwrap();
    #[cfg(windows)]
    {
	    use std::os::windows::fs::OpenOptionsExt;
	    // Reading is allowed, but Windows will refuse to replace this executable.
        let _held = fs::File::options()
            .read(true)
            .share_mode(1)
            .open(&tool)
            .unwrap();
        failure(shuttle(root, "run").output().unwrap(), "tool.exe");
        assert_previous();
        assert!(!blocked.exists());
    }
    assert_run(shuttle(root, "run").output().unwrap(), 42, "");
    assert!(fs::read(&library).unwrap() != previous[1]);
    run(&executable("new"), 42, "");
    run(&blocked, 21, "");
    run(&tool, 21, "");
}

#[test]
fn run_selects_only_executables_and_inherits_standard_input() {
    let work = Directory::new("run targets");
    let app = work.0.join("app");
    failure(shuttle(&work.0, "run").output().unwrap(), "no build.k");
    write(&app, "src/api.co", "pub fn<int> value() = 1;\n");
    let library = "target library entry=\"src/api.co\"";
    let echo = "target executable name=\"echo\" entry=\"src/echo.co\"";
    let other = "target executable name=\"other\" entry=\"src/other.co\"";
    write(&app, "build.k", &format!("project tools {{\n{library}\n}}"));
    failure(
        shuttle(&app, "run").output().unwrap(),
        "no executable targets",
    );
    write(
        &app,
        "src/echo.co",
        "using std::console;\npub fn<int> main() {\n    std::println(std::input());\n    return 19;\n}\n",
    );
    write(&app, "src/other.co", "pub fn<int> main() = 23;\n");
    write(
        &app,
        "build.k",
        &format!("project tools {{\n{library}\n{echo}\n{other}\n}}"),
    );
    failure(
        shuttle(&app, "run").output().unwrap(),
        "available executables: echo, other",
    );
    failure(
        shuttle(&app, "run")
            .args(["--target", "tools"])
            .output()
            .unwrap(),
        "is a library",
    );
    failure(
        shuttle(&app, "run")
            .args(["--target", "unknown"])
            .output()
            .unwrap(),
        "unknown executable",
    );
    assert!(!app.join("build").exists());
    assert_run(
        shuttle(&work.0, "run")
            .args(["app/src", "--target", "other"])
            .output()
            .unwrap(),
        23,
        "",
    );

    write(
        &app,
        "build.k",
        &format!("project tools {{\n{library}\n{echo}\n}}"),
    );
    let mut child = shuttle(&work.0, "run")
        .args(["--manifest-path", "app/build.k"])
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::piped())
        .spawn()
        .unwrap();
    child
        .stdin
        .take()
        .unwrap()
        .write_all(b"from stdin\n")
        .unwrap();
    assert_run(child.wait_with_output().unwrap(), 19, "from stdin\n");
}

#[test]
fn whole_project_runs_keep_each_executables_library_bindings() {
    let work = Directory::new("run providers");
    let root = &work.0;
    let api = root.join("api");
    let library = "project Shared { target library entry=\"src/api.co\" }";
    write(&api, "build.k", library);
    write(&api, "src/api.co", "pub fn<int> value() = 10;\n");
    let prebuilt = artifact(&mut build(&api));
    write(&api, "src/api.co", "pub fn<int> value() = 20;\n");
    let wrapper = |name: &str, provider: &str, prebuilt: bool| {
        format!(
            r#"project "{name}" {{
        dependency "Shared" path="{provider}" prebuilt=#{prebuilt}
        target library entry="src/api.co" {{ uses "Shared" }}
    }}"#
        )
    };
    for (name, prebuilt) in [("Left", true), ("Right", false)] {
        write(
            &root.join(name),
            "build.k",
            &wrapper(name, "../api", prebuilt),
        );
        write(
            &root.join(name),
            "src/api.co",
            &format!("using Shared : value;\npub fn<int> from{name}() = value();\n"),
        );
        write(
            root,
            &format!("src/{name}.co"),
            &format!("using {name} : from{name};\npub fn<int> main() = from{name}();\n"),
        );
    }
    let manifest = r#"project app {
        dependency "Left" path="Left"
        dependency "Right" path="Right"
        target executable entry="src/Left.co" { uses "Left" }
        target executable name="second" entry="src/Right.co" { uses "Right" }
    }"#;
    write(root, "build.k", manifest);
    assert_run(shuttle(root, "run").output().unwrap(), 10, "");
    let second = root
        .join("build")
        .join(prebuilt.parent().unwrap().file_name().unwrap())
        .join(format!("second{}", env::consts::EXE_SUFFIX));
    run(&second, 20, "");

    let v2 = root.join("v2");
    write(&v2, "build.k", library);
    write(&v2, "src/api.co", "pub fn<int> value() = 30;\n");
    write(
        &root.join("Right"),
        "build.k",
        &wrapper("Right", "../v2", false),
    );
    assert_run(
        shuttle(root, "run")
            .args(["--target", "second"])
            .output()
            .unwrap(),
        30,
        "",
    );
    write(
        root,
        "build.k",
        &manifest.replace("uses \"Left\"", "uses \"Left\"; uses \"Right\""),
    );
    failure(
        shuttle(root, "run").output().unwrap(),
        "module 'Shared' is supplied by",
    );
}

fn has_clang() -> bool {
    env::var_os("CLOTH_CLANG").is_some() || Command::new("clang").arg("--version").output().is_ok()
}

fn vendor_archive(dir: &Path, source: &str, bits: Option<&str>) -> PathBuf {
    write(dir, "vendor.c", source);
    let cc = env::var_os("CC").unwrap_or_else(|| if cfg!(windows) { "gcc" } else { "cc" }.into());
    let mut compile = Command::new(cc);
    if let Some(bits) = bits {
        compile.arg(format!("-m{bits}"));
    }
    success(
        compile
            .current_dir(dir)
            .args(["-c", "vendor.c", "-o", "vendor.o"])
            .output()
            .unwrap(),
    );
    success(
        Command::new(env::var_os("AR").unwrap_or_else(|| "ar".into()))
            .current_dir(dir)
            .args(["crs", "libmeter.a", "vendor.o"])
            .output()
            .unwrap(),
    );
    fs::remove_file(dir.join("vendor.c")).unwrap();
    fs::remove_file(dir.join("vendor.o")).unwrap();
    dir.join("libmeter.a")
}

#[test]
fn c_archives_follow_source_and_prebuilt_providers_to_both_executables() {
    if !has_clang() {
        return;
    }
    let work = Directory::new("archive projects π");
    let base = work.0.join("base");
    let meter = work.0.join("meter");
    let app = work.0.join("app");
    let bits = env::var("SHUTTLE_TEST_TARGET_BITS").ok();
    // All three archives share a filename. The target archive calls the module's
    // archive, which calls the archive from the transitive Base provider.
    let scale = vendor_archive(
        &base.join("vendor"),
        "int scale(int n) { return n * 2; }",
        bits.as_deref(),
    );
    vendor_archive(
        &meter.join("vendor"),
        "int adjust(int); int reading(void) { return adjust(20); }",
        bits.as_deref(),
    );
    vendor_archive(
        &meter.join("Meter/vendor"),
        "int scale(int); int adjust(int n) { return scale(n + 1); }",
        bits.as_deref(),
    );
    write(
        &base,
        "build.k",
        r#"project Base {
        target library entry="src/api.co" { native c { archive "vendor/libmeter.a" } }
    }"#,
    );
    write(&base, "src/api.co", "pub fn<int> version() = 1;\n");
    write(
        &meter,
        "build.k",
        r#"project meter {
        include Meter
        dependency Base path="../base"
        target library module="Meter" { native c { archive "vendor/libmeter.a" } }
    }"#,
    );
    write(
        &meter,
        "Meter/module.k",
        r#"module Meter api="src/api.co" {
        uses Base
        native c {
            include-dir "private headers"
            archive "vendor/libmeter.a"
        }
    }"#,
    );
    write(
        &meter,
        "Meter/private headers/meter.h",
        "int reading(void);\n",
    );
    let api = "interop<C> {\n#include \"meter.h\"\n}\n\
        pub fn<int> reading() = interop<C>(\"reading\");\n\
        pub fn<T> choose<T>(T yes, T no) = if (reading() == 42) yes else no;\n";
    write(&meter, "Meter/src/api.co", api);
    let consumer = r#"project app {
        dependency Meter path="../meter"
        target executable entry="src/main.co" { uses Meter }
        target executable name="other" entry="src/other.co" { uses Meter }
    }"#;
    write(&app, "build.k", consumer);
    write(
        &app,
        "src/main.co",
        "using Meter : choose;\npub fn<int> main() = choose<int>(42, 1);\n",
    );
    write(
        &app,
        "src/other.co",
        "using Meter : reading;\npub fn<int> main() = reading();\n",
    );
    let executable = artifact(&mut build(&app));
    let other = executable.with_file_name(format!("other{}", env::consts::EXE_SUFFIX));
    assert_run(shuttle(&app, "run").output().unwrap(), 42, "");
    run(&other, 42, "");

    artifact(&mut build(&base));
    let base_dep = fs::read_to_string(meter.join("build.k")).unwrap();
    write(
        &meter,
        "build.k",
        &base_dep.replace("path=\"../base\"", "path=\"../base\" prebuilt=#true"),
    );
    let provider = artifact(&mut build(&meter));
    let published = fs::read(&provider).unwrap();
    write(
        &meter,
        "Meter/private headers/meter.h",
        "int renamed_reading(void);\n",
    );
    failure(
        build(&meter).output().unwrap(),
        "undeclared identifier 'reading'",
    );
    assert_eq!(fs::read(&provider).unwrap(), published);
    fs::remove_file(meter.join("Meter/private headers/meter.h")).unwrap();
    write(
        &app,
        "build.k",
        &consumer.replace("path=\"../meter\"", "path=\"../meter\" prebuilt=#true"),
    );
    let prebuilt = || {
        let mut command = shuttle(&app, "run");
        command.env("CLOTH_CLANG", "cloth-missing-clang");
        command
    };
    assert_run(prebuilt().output().unwrap(), 42, "");
    run(&other, 42, "");
    let previous = [&executable, &other, &provider].map(|path| fs::read(path).unwrap());

    let private_call = api.replace("if (reading()", "if (privateReading()");
    write(
        &meter,
        "Meter/src/api.co",
        &format!("{private_call}fn<int> privateReading() = interop<C>(\"reading\");\n"),
    );
    failure(
        prebuilt().output().unwrap(),
        "must be called through its provider's public function",
    );
    write(
        &meter,
        "Meter/src/api.co",
        &format!("{api}pub fn<int> calibration() = 1;\n"),
    );
    failure(
        prebuilt().output().unwrap(),
        "rebuild prebuilt library 'Meter'",
    );
    write(&meter, "Meter/src/api.co", api);
    fs::remove_file(&scale).unwrap();
    let missing = prebuilt().output().unwrap();
    assert!(String::from_utf8_lossy(&missing.stderr).contains("target 'Base'"));
    failure(missing, "libmeter.a");
    assert_eq!(
        [&executable, &other, &provider].map(|path| fs::read(path).unwrap()),
        previous
    );
    run(&executable, 42, "");
    run(&other, 42, "");
}

#[test]
fn workspace_libraries_can_import_the_same_private_c_helper() {
    if !has_clang() {
        return;
    }
    let work = Directory::new("shared private helper");
    let root = &work.0;
    write(
        root,
        "build.k",
        r#"project app {
        target library module=Left name=left entry="src/left.co" { native c { include-dir "left" } }
        target library module=Right name=right entry="src/right.co" { native c { include-dir "right" } }
        target executable entry="src/main.co" {
            uses Left
            uses Right
        }
    }"#,
    );
    write(
        root,
        "left/value.h",
        "static int private_value(void) { return 40; }\n",
    );
    write(
        root,
        "right/value.h",
        "static int private_value(void) { return 2; }\n",
    );
    write(
        root,
        "src/helper.co",
        "interop<C> {\n#include \"value.h\"\n}\npub fn<int> value() = interop<C>(\"private_value\");\n",
    );
    write(
        root,
        "src/left.co",
        "using helper : value;\npub fn<int> left() = value();\n",
    );
    write(
        root,
        "src/right.co",
        "using helper : value;\npub fn<int> right() = value();\n",
    );
    write(
        root,
        "src/main.co",
        "using Left : left;\nusing Right : right;\npub fn<int> main() = left() + right();\n",
    );
    assert_run(shuttle(root, "run").output().unwrap(), 42, "");
}

#[test]
fn standalone_targets_check_the_archive_before_publication() {
    if !has_clang() {
        return;
    }
    let work = Directory::new("standalone archive");
    let dir = &work.0;
    let bits = env::var("SHUTTLE_TEST_TARGET_BITS").ok();
    let archive = vendor_archive(
        &dir.join("vendor"),
        "int reading(void) { return 42; }",
        bits.as_deref(),
    );
    write(
        dir,
        "build.k",
        r#"project App {
        target executable entry="src/main.co" { native c { archive "vendor/libmeter.a" } }
        target library name="api" module=Api entry="src/api.co" { native c { archive "vendor/libmeter.a" } }
    }"#,
    );
    write(dir, "src/api.co", "pub fn<int> value() = 42;\n");
    write(
        dir,
        "src/main.co",
        "interop<C> { int reading(void); }\nfn<int> reading() = interop<C>(\"reading\");\npub fn<int> main() = reading();\n",
    );
    let library = artifact(build(dir).arg("api"));
    let executable = artifact(&mut build(dir));
    let original = fs::read(&library).unwrap();
    fs::write(&archive, b"invalid archive").unwrap();
    failure(
        build(dir).arg("api").output().unwrap(),
        "invalid static archive",
    );
    fs::write(&archive, b"!<thin>\n").unwrap();
    failure(build(dir).output().unwrap(), "thin archive");
    #[cfg(any(target_arch = "x86_64", target_arch = "x86"))]
    {
        fs::remove_file(&archive).unwrap();
        let opposite = match bits.as_deref() {
            Some("32") => "64",
            Some("64") => "32",
            _ if cfg!(target_pointer_width = "64") => "32",
            _ => "64",
        };
        vendor_archive(
            &dir.join("vendor"),
            "int reading(void) { return 42; }",
            Some(opposite),
        );
        failure(build(dir).arg("api").output().unwrap(), "member 'vendor.o'");
    }
    assert_eq!(fs::read(library).unwrap(), original);
    run(&executable, 42, "");
}

#[test]
fn c_body_uses_a_header_without_companion_source() {
    if !has_clang() {
        return;
    }
    let work = Directory::new("C header macro");
    write(
        &work.0,
        "build.k",
        r#"project "reader" {
        target "executable" entry="src/main.co" { native "c" { include-dir "vendor/include" } }
    }"#,
    );
    write(
        &work.0,
        "src/main.co",
        "interop<C> {\n#include \"meter.h\"\n}\n\
        fn<bool> ready(int<32> flags) = interop<C> { return flags & METER_READY; };\n\
        pub fn<int> main() = if (ready(256) && !ready(1)) 42 else 1;\n",
    );
    write(
        &work.0,
        "vendor/include/meter.h",
        "#define METER_READY 0x100\n",
    );
    assert_run(shuttle(&work.0, "run").output().unwrap(), 42, "");
}

#[test]
fn generated_byte_borrows_check_the_header_and_survive_prebuilt_distribution() {
    if !has_clang() {
        return;
    }
    let work = Directory::new("borrowed bytes π");
    let meter = work.0.join("meter");
    let app = work.0.join("app");
    let manifest = r#"project meter {
        target library module=MeterRaw {
            native c {
                include-dir "vendor"
                source "vendor/bytes.c"
                bindings MeterRaw header="bytes.h" {
                    select meter_checksum as=checksum { borrow data count=length }
                    select pair {
                        borrow first count=n
                        borrow second count=m
                    }
                }
            }
        }
    }"#;
    write(&meter, "build.k", manifest);
    let header = include_str!("../../Compiler/Tests/Frontend/Driver/Inputs/c-interop/bytes.h");
    let extra = "typedef const meter_byte *byte_view;\nstatic inline int pair(byte_view first, meter_count n, int tag, const meter_byte second[], size_t m) { return n == 3 && m == 1 && first[1] == 255 && second[0] == 11 && tag == 2; }\n";
    write(&meter, "vendor/bytes.h", &format!("{header}{extra}"));
    write(
        &meter,
        "vendor/bytes.c",
        include_str!("../../Compiler/Tests/Frontend/Driver/Inputs/c-interop/bytes.c"),
    );
    let consumer = "project app {\ndependency MeterRaw path=\"../meter\"\ntarget executable entry=\"src/main.co\" { uses MeterRaw }\n}";
    write(&app, "build.k", consumer);
    write(
        &app,
        "src/main.co",
        "using MeterRaw: checksum, pair;\npub fn<int> main() {\nunsigned int<8>[] bytes = [0, 255, 7];\nif (checksum(bytes, 2) != 826 || checksum([], 2) != 2) return 1;\nreturn if (pair(bytes, if (true) { bytes = [11]; 2; } else 0, bytes) == 1) 42 else 2;\n}\n",
    );
    assert_run(shuttle(&app, "run").output().unwrap(), 42, "");
    let object = artifact(&mut build(&meter));
    let sidecar = object.with_extension("MeterRaw.co");
    let api = fs::read_to_string(&sidecar).unwrap();
    assert!(
        api.contains("checksum(final unsigned int<8>[] data, unsigned int<32> seed)"),
        "{api}"
    );
    assert!(
        api.contains(
            "pair(final unsigned int<8>[] first, int<32> tag, final unsigned int<8>[] second)"
        ),
        "{api}"
    );

    for (bad, reason) in [
        ("select meter_checksum", "requires a borrow declaration"),
        (
            "select meter_checksum { borrow missing count=length }",
            "unknown buffer parameter",
        ),
        (
            "select meter_checksum { borrow data count=seed }",
            "immediately following size_t",
        ),
    ] {
        write(
            &meter,
            "build.k",
            &manifest.replace(
                "select meter_checksum as=checksum { borrow data count=length }",
                bad,
            ),
        );
        let output = build(&meter).output().unwrap();
        assert!(String::from_utf8_lossy(&output.stderr).contains("bytes.h:"));
        failure(output, reason);
    }
    write(&meter, "build.k", manifest);
    for (from, to, reason) in [
        (
            "const meter_byte *data",
            "meter_byte *data",
            "nonvolatile unsigned bytes",
        ),
        (
            "const meter_byte *data",
            "const volatile meter_byte *data",
            "nonvolatile unsigned bytes",
        ),
        (
            "meter_count length",
            "int length",
            "immediately following size_t",
        ),
    ] {
        write(
            &meter,
            "vendor/bytes.h",
            &format!("{}{extra}", header.replace(from, to)),
        );
        failure(build(&meter).output().unwrap(), reason);
    }
    assert_eq!(fs::read_to_string(&sidecar).unwrap(), api);
    fs::remove_dir_all(meter.join("vendor")).unwrap();
    write(
        &app,
        "build.k",
        &consumer.replace("path=\"../meter\"", "path=\"../meter\" prebuilt=#true"),
    );
    let prebuilt = || {
        shuttle(&app, "run")
            .env("CLOTH_CLANG", "missing-clang")
            .env("LIBCLANG_PATH", "missing-libclang")
            .output()
            .unwrap()
    };
    assert_run(prebuilt(), 42, "");
    write(
        &app,
        "src/main.co",
        "using MeterRaw: pair;\npub fn<int> main() = if (pair([0, 255, 7], 2, [11]) == 1) 42 else 1;\n",
    );
    fs::write(
        sidecar,
        api.replace("final unsigned int<8>[] data", "unsigned int<8> data"),
    )
    .unwrap();
    failure(prebuilt(), "rebuild prebuilt library 'MeterRaw'");
}

#[test]
fn generated_header_api_rebuilds_relocates_and_ships_without_its_headers() {
    if !has_clang() {
        return;
    }
    let work = Directory::new("header bindings π");
    let meter = work.0.join("provider");
    let app = work.0.join("app");
    let manifest = r#"project meter {
        target library module=MeterRaw {
            native c {
                include-dir "vendor headers"
                bindings MeterRaw header="meter.h" {
                    select meter_status
                    select METER_COUNT as=count
                }
            }
        }
    }"#;
    let types = "#include <stddef.h>\ntypedef size_t meter_size;\ntypedef int meter_word;\n#define METER_COUNT ((meter_size)2)\n#define TWICE(x) ((x) + (x))\n";
    let header = "#include \"types.h\"\nstatic inline meter_word meter_status(meter_size n) { return (meter_word)(40 + n); }\n";
    let package = |dir: &Path, types: &str| {
        write(dir, "build.k", manifest);
        write(dir, "vendor headers/types.h", types);
        write(dir, "vendor headers/meter.h", header);
    };
    package(&meter, types);
    let consumer = r#"project reader {
        dependency MeterRaw path="../provider"
        target executable entry="src/main.co" { uses MeterRaw }
    }"#;
    write(&app, "build.k", consumer);
    write(
        &app,
        "src/main.co",
        "using MeterRaw: meter_status, count;\npub fn<int> main() = meter_status(count()) -> int;\n",
    );
    assert_run(shuttle(&app, "run").output().unwrap(), 42, "");
    let provider = artifact(&mut build(&meter));
    let api = provider.with_extension("MeterRaw.co");
    let source = fs::read_to_string(&api).unwrap();
    assert!(source.contains("fn<int<32>> meter_status(usize n)"));
    assert!(source.contains("fn<usize> count() = 2;"));
    assert!(!source.contains("TWICE"));

    let changed = types
        .replace("int meter_word", "short meter_word")
        .replace("meter_size)2", "meter_size)3");
    write(&meter, "vendor headers/types.h", &changed);
    artifact(&mut build(&meter));
    let source = fs::read_to_string(&api).unwrap();
    assert!(source.contains("fn<int<16>> meter_status("));
    assert!(source.contains("fn<usize> count() = 3;"));
    assert_run(shuttle(&app, "run").output().unwrap(), 43, "");
    let relocated = work.0.join("second checkout").join("provider");
    package(&relocated, &changed);
    let moved = artifact(&mut build(&relocated)).with_extension("MeterRaw.co");
    assert_eq!(fs::read(moved).unwrap(), source.as_bytes());

    let object = fs::read(&provider).unwrap();
    write(
        &meter,
        "build.k",
        &manifest.replace("select meter_status", "select TWICE"),
    );
    let unsupported = build(&meter).output().unwrap();
    let error = String::from_utf8_lossy(&unsupported.stderr);
    for expected in [
        "build.k:",
        "types.h:5:9",
        "TWICE",
        "function-like macro",
        "handwritten C body",
    ] {
        assert!(error.contains(expected), "{error}");
    }
    assert!(!unsupported.status.success());
    assert_eq!(fs::read(&provider).unwrap(), object);
    assert_eq!(fs::read(&api).unwrap(), source.as_bytes());
    write(&meter, "build.k", manifest);

    fs::remove_dir_all(meter.join("vendor headers")).unwrap();
    write(
        &app,
        "build.k",
        &consumer.replace(
            "path=\"../provider\"",
            "path=\"../provider\" prebuilt=#true",
        ),
    );
    let prebuilt = || {
        shuttle(&app, "run")
            .env("CLOTH_CLANG", "missing-clang")
            .env("LIBCLANG_PATH", "missing-libclang")
            .output()
            .unwrap()
    };
    assert_run(prebuilt(), 43, "");
    fs::write(&api, source.replace("usize n)", "usize other)")).unwrap();
    failure(prebuilt(), "rebuild prebuilt library 'MeterRaw'");
    fs::remove_file(&api).unwrap();
    failure(prebuilt(), "reading generated API");
    assert_eq!(fs::read(&provider).unwrap(), object);
}

#[test]
fn header_discovery_limits_exports_and_reports_skipped_declarations() {
    if !has_clang() {
        return;
    }
    let work = Directory::new("discover C header");
    let root = &work.0;
    let manifest = r#"project reader {
        target executable entry="src/main.co" {
            native c {
                include-dir "vendor"
                bindings MeterRaw header="meter.h"
            }
        }
    }"#;
    write(root, "build.k", manifest);
    write(
        root,
        "vendor/types.h",
        "typedef unsigned short meter_word;\nstatic int incidental(void) { return 9; }\n",
    );
    write(
        root,
        "vendor/meter.h",
        "#include \"types.h\"\n#define METER_SCALE 1.75\n#define METER_READY ((_Bool)1)\n#define METER_TYPE unsigned int\n#define DOUBLE(x) ((x) + (x))\nchar *label(void);\nenum { OFFSET = 2 };\nstatic inline meter_word meter_status(int fn, int arg0) { return fn + arg0; }\nstatic inline int fn(void) { return 42; }\n#define TEMP_VALUE 9\n#undef TEMP_VALUE\nint adjusted(int);\n#define adjusted(x) ((x) + 1)\n",
    );
    write(
        root,
        "src/main.co",
        "using MeterRaw: meter_status, OFFSET, METER_SCALE, METER_READY;\npub fn<int> main() = if (METER_READY() && METER_SCALE() == 1.75) meter_status(40, OFFSET()) -> int else 1;\n",
    );
    let built = build(root).output().unwrap();
    let error = String::from_utf8_lossy(&built.stderr);
    assert!(built.status.success(), "{error}");
    for message in [
        "meter.h:4:9",
        "METER_TYPE",
        "function-like macro",
        "unsupported C type 'char *'",
        "Give the selection an 'as' name",
        "cannot generate 'adjusted': function-like macro",
    ] {
        assert!(error.contains(message), "{error}");
    }
    let executable = Path::new(std::str::from_utf8(&built.stdout).unwrap().trim());
    run(executable, 42, "");
    let source = fs::read_to_string(executable.with_file_name("reader.MeterRaw.co")).unwrap();
    assert!(
        source.contains("fn<unsigned int<16>> meter_status(int<32> arg0_, int<32> arg0)"),
        "{source}"
    );
    assert!(!source.contains("incidental"));
    assert!(!error.contains("TEMP_VALUE") && !source.contains("TEMP_VALUE"));
    assert!(!error.contains("cannot generate 'types.h'"));
    write(
        root,
        "build.k",
        &manifest.replace(
            "header=\"meter.h\"",
            "header=\"meter.h\" { select fn as=answer }",
        ),
    );
    write(
        root,
        "src/main.co",
        "using MeterRaw: answer;\npub fn<int> main() = answer();\n",
    );
    assert_run(shuttle(root, "run").output().unwrap(), 42, "");
    write(root, "src/MeterRaw.clib", "pub fn<int> answer() = 7;\n");
    let clash = build(root).output().unwrap();
    assert!(String::from_utf8_lossy(&clash.stderr).contains("build.k:"));
    failure(clash, "MeterRaw.clib");
    run(executable, 42, "");
}

#[test]
fn included_generated_api_uses_the_target_width_and_the_selected_dependency() {
    if !has_clang() {
        return;
    }
    let work = Directory::new("included generated API");
    let provider = work.0.join("provider");
    let middle = work.0.join("middle");
    let app = work.0.join("app");
    write(
        &provider,
        "build.k",
        "project meter {\ninclude Meter\ntarget library module=MeterRaw\n}\n",
    );
    write(
        &provider,
        "Meter/module.k",
        "module MeterRaw {\nnative c {\ninclude-dir include\nbindings MeterRaw header=\"meter.h\"\n}\n}\n",
    );
    write(
        &provider,
        "Meter/include/meter.h",
        "#include <stddef.h>\n#define WORD_BITS ((size_t)(sizeof(size_t) * 8))\nstatic inline int meter_status(size_t bits) { return bits == WORD_BITS ? 42 : 1; }\n",
    );
    write(
        &middle,
        "build.k",
        "project facade {\ndependency MeterRaw path=\"../provider\" prebuilt=#true\ntarget library module=Meter entry=\"src/api.co\" { uses MeterRaw }\n}\n",
    );
    write(
        &middle,
        "src/api.co",
        "using MeterRaw: meter_status, WORD_BITS;\npub fn<int> reading() = meter_status(WORD_BITS());\n",
    );
    write(
        &app,
        "build.k",
        "project reader {\ndependency Meter path=\"../middle\"\ndependency MeterRaw path=\"../provider\"\ntarget executable entry=\"src/main.co\" {\nuses Meter\nuses MeterRaw\n}\n}\n",
    );
    write(
        &app,
        "src/main.co",
        "using Meter: reading;\npub fn<int> main() = reading();\n",
    );
    // The direct source dependency wins even before the first provider publication.
    assert_run(shuttle(&app, "run").output().unwrap(), 42, "");
    let widths: &[u32] = if cfg!(any(target_arch = "x86", target_arch = "x86_64")) {
        &[32, 64]
    } else {
        &[usize::BITS]
    };
    for bits in widths {
        let object = artifact(build(&provider).arg("--target-bits").arg(bits.to_string()));
        let api = fs::read_to_string(object.with_extension("MeterRaw.co")).unwrap();
        assert!(
            api.contains(&format!("fn<usize> WORD_BITS() = {bits};")),
            "{api}"
        );
        fs::remove_file(object).unwrap();
    }
    // Checking a library's API only needs the prebuilt sources. The final executable needs the object.
    fs::remove_file(provider.join("Meter/include/meter.h")).unwrap();
    artifact(build(&middle).env("CLOTH_CLANG", "missing-clang"));
}

#[test]
fn generated_imports_follow_their_owning_library_through_shared_sources() {
    if !has_clang() {
        return;
    }
    let work = Directory::new("scoped header modules");
    let root = &work.0;
    write(
        root,
        "build.k",
        r#"project reader {
        target library module=Left name=left entry="src/left.co" {
            native c {
                include-dir "left"
                bindings Raw header="value.h"
            }
        }
        target library module=Right name=right entry="src/right.co" {
            native c {
                include-dir "right"
                bindings Raw header="value.h"
            }
        }
        target executable entry="src/main.co" {
            uses Left
            uses Right
        }
    }"#,
    );
    for (owner, c_type, value) in [("left", "int", 40), ("right", "short", 2)] {
        write(
            root,
            &format!("{owner}/value.h"),
            &format!("static inline {c_type} read_value(void) {{ return {value}; }}\n"),
        );
        write(
            root,
            &format!("src/{owner}.co"),
            &format!("using helper: value;\npub fn<int> {owner}() = value();\n"),
        );
    }
    write(
        root,
        "src/helper.co",
        "using Raw: read_value;\npub fn<int> value() = read_value() -> int;\n",
    );
    write(
        root,
        "src/main.co",
        "using Left: left;\nusing Right: right;\npub fn<int> main() = left() + right();\n",
    );
    assert_run(shuttle(root, "run").output().unwrap(), 42, "");
    let client = root.join("client");
    write(
        &client,
        "build.k",
        r#"project client {
        dependency Left path=".." prebuilt=#true
        dependency Right path=".." prebuilt=#true
        target executable entry="src/main.co" {
            uses Left
            uses Right
        }
    }"#,
    );
    fs::remove_file(root.join("left/value.h")).unwrap();
    fs::remove_file(root.join("right/value.h")).unwrap();
    write(
        &client,
        "src/main.co",
        &fs::read_to_string(root.join("src/main.co")).unwrap(),
    );
    assert_run(
        shuttle(&client, "run")
            .env("CLOTH_CLANG", "missing-clang")
            .output()
            .unwrap(),
        42,
        "",
    );
}

#[test]
fn c_binding_runs_from_source_and_from_a_prebuilt_provider() {
    if !has_clang() {
        return;
    }
    let work = Directory::new("C bindings π");
    let api = work.0.join("provider");
    let app = work.0.join("consumer");
    write(
        &api,
        "build.k",
        r#"project "meter" {
        include "Meter"
        target "library" module="Meter" { native "c" { include-dir "vendor headers" } }
    }"#,
    );
    write(
        &api,
        "Meter/module.k",
        r#"module "Meter" api="src/api.co" {
        native "c" { source "vendor/add.c" }
    }"#,
    );
    write(
        &api,
        "Meter/src/api.co",
        "interop<C> {\n#include \"add.h\"\n#include <string.h>\n}\n\
        pub fn<int<32>> addOne(int<32> n) = interop<C>(\"add_one\");\n\
        pub fn<int<64>> advance(int<64> reading, int<8> step, unsigned int<16> ticks) = interop<C>(\"meter_advance\");\n\
        pub fn<float<64>> calibrate(float sample, float<64> offset) = interop<C> { return sample + offset; };\n\
        pub fn<usize> labelEnd(usize start) = interop<C> { return start + strlen(meter_label()); };\n\
        pub fn<bool> invert(bool value) = interop<C>(\"meter_invert\");\n\
        pub fn<bool> ready(int<32> flags) = interop<C> { return flags & METER_READY; };\n",
    );
    let header = "#include <stdint.h>\n#define METER_READY 0x100\n_Bool meter_invert(_Bool value);\n\
        int64_t meter_advance(int64_t reading, int8_t step, uint16_t ticks);\n\
        const char *meter_label(void);\n";
    write(
        &api,
        "vendor headers/add.h",
        &format!("{header}int32_t add_one(int32_t n);\n"),
    );
    write(
        &api,
        "Meter/vendor/add.c",
        "#include \"add.h\"\nint32_t add_one(int32_t n) { return n + 1; }\n\
        int64_t meter_advance(int64_t reading, int8_t step, uint16_t ticks) { return reading + step * ticks; }\n\
        _Bool meter_invert(_Bool value) { return !value; }\n\
        const char *meter_label(void) { return \"meter\"; }\n",
    );
    let consumer = |prebuilt| {
        format!(
            r#"project "answer" {{
        dependency "Meter" path="../provider" prebuilt=#{prebuilt}
        target "executable" entry="src/main.co" {{ uses "Meter" }}
    }}"#
        )
    };
    write(
        &app,
        "src/main.co",
        "using Meter : addOne, advance, calibrate, labelEnd, invert, ready;\n\
        pub fn<int> main() {\n\
            if (advance(4294967296, -1, 65535) != 4294901761) return 2;\n\
            float<64> expected = 16777217.75;\n\
            if (calibrate(0.5, 16777217.25) != expected) return 3;\n\
            if (labelEnd(0) != 5 || labelEnd(usize::max - 5) != usize::max) return 4;\n\
            return if (invert(ready(0)) && !invert(ready(256))) addOne(41) else 1;\n\
        }\n",
    );
    write(&app, "build.k", &consumer(false));
    assert_run(shuttle(&app, "run").output().unwrap(), 42, "");
    let library = artifact(&mut build(&api));
    let original = fs::read(&library).unwrap();
    write(
        &api,
        "vendor headers/add.h",
        &format!("{header}uint32_t add_one(int32_t n);\n"),
    );
    failure(
        build(&api).output().unwrap(),
        "C signature mismatch for add_one",
    );
    assert_eq!(fs::read(&library).unwrap(), original);

    fs::remove_file(api.join("vendor headers/add.h")).unwrap();
    fs::remove_file(api.join("Meter/vendor/add.c")).unwrap();
    write(&app, "build.k", &consumer(true));
    assert_run(
        shuttle(&app, "run")
            .env("CLOTH_CLANG", "cloth-missing-clang")
            .output()
            .unwrap(),
        42,
        "",
    );
}

#[test]
fn prebuilt_library_checks_folded_public_constants() {
    let work = Directory::new("prebuilt constants");
    let api = work.0.join("provider");
    let app = work.0.join("consumer");
    write(
        &api,
        "build.k",
        r#"project "limits" { target "library" entry="src/api.co" module="Limits" }"#,
    );
    let source = "pub const string VERSION = \"1.0\"; pub typedef<struct> Packet { pub const int SIZE = 6 * 7; }";
    write(&api, "src/api.co", source);
    write(
        &app,
        "build.k",
        r#"project "client" {
        dependency "Limits" path="../provider" prebuilt=#true
        target "executable" entry="src/main.co" { uses "Limits" }
    }"#,
    );
    write(
        &app,
        "src/main.co",
        "using Limits: Packet; pub fn<int> main() = Packet.SIZE;",
    );
    artifact(&mut build(&api));
    write(&api, "src/api.co", &source.replace("6 * 7", "42"));
    run(&artifact(&mut build(&app)), 42, "");
    for changed in [source.replace("1.0", "1.1"), source.replace("6 * 7", "43")] {
        write(&api, "src/api.co", &changed);
        failure(
            build(&app).output().unwrap(),
            "rebuild prebuilt library 'Limits'",
        );
    }
}

#[test]
fn prebuilt_library_must_match_the_named_argument_interface() {
    let work = Directory::new("prebuilt API π");
    let api = work.0.join("provider");
    let app = work.0.join("consumer");
    write(
        &api,
        "build.k",
        r#"project "calculator" { target "library" entry="src/api.co" name="math-lib" module="Arithmetic" }"#,
    );
    let signature = "pub fn<int> diff(int left, int right) = left - right;\n";
    let overload = "pub fn<int> diff(bool flag) = 0;\n";
    write(&api, "src/api.co", &format!("{signature}{overload}"));
    write(
        &app,
        "build.k",
        r#"project "answer" {
            dependency "Arithmetic" path="../provider" prebuilt=#true
            target "executable" entry="src/main.co" { uses "Arithmetic" }
        }"#,
    );
    write(
        &app,
        "src/main.co",
        "using Arithmetic : diff;\nusing std::console;\n\
         pub fn<void> main() { std::println(diff(left=43, right=1)); }\n",
    );
    let library = artifact(&mut build(&api));
    let executable = artifact(&mut build(&app));
    run(&executable, 0, "42\n");

    let body_edit = signature.replace("left - right", "left + right");
    write(&api, "src/api.co", &format!("{overload}{body_edit}"));
    assert_run(shuttle(&app, "run").output().unwrap(), 0, "42\n");
    let previous = fs::read(&executable).unwrap();

    // The caller supplies both arguments, so the native linker alone would accept either object.
    let default_added = signature.replace("int right)", "int right ?: 1)");
    write(&api, "src/api.co", &format!("{overload}{default_added}"));
    failure(
        build(&app).output().unwrap(),
        "rebuild prebuilt library 'Arithmetic'",
    );
    let swapped = signature.replace("left, int right", "right, int left");
    write(&api, "src/api.co", &format!("{overload}{swapped}"));
    failure(
        shuttle(&app, "run").output().unwrap(),
        "rebuild prebuilt library 'Arithmetic' (target 'math-lib'",
    );
    assert_eq!(fs::read(&executable).unwrap(), previous);
    run(&executable, 0, "42\n");

    artifact(&mut build(&api));
    assert_run(shuttle(&app, "run").output().unwrap(), 0, "42\n");

    // An old provider can use the previous string layout behind an entirely scalar public API.
    let mut old = fs::read(&library).unwrap();
    let record = b"cloth-interface-v2\n";
    let start = old
        .windows(record.len())
        .position(|bytes| bytes == record)
        .unwrap();
    old[start..start + record.len()].copy_from_slice(b"cloth-interface-v1\n");
    fs::write(&library, old).unwrap();
    let rejected = build(&app).output().unwrap();
    assert!(
        String::from_utf8_lossy(&rejected.stderr).contains("unsupported Cloth interface record")
    );
    failure(rejected, "rebuild prebuilt library 'Arithmetic'");
    run(&executable, 0, "42\n");

    // A native object without an interface record must also fail before linking.
    write(&api, "src/plain.co", "pub fn<int> main() = 0;\n");
    let mut cloth = Command::new(compiler_path());
    if let Ok(bits) = env::var("SHUTTLE_TEST_TARGET_BITS") {
        cloth.args(["--target-bits", &bits]);
    }
    success(
        cloth
            .current_dir(&api)
            .args([
                "--src",
                "src/plain.co",
                "--kind",
                "executable",
                "--emit-object",
            ])
            .arg(&library)
            .output()
            .unwrap(),
    );
    let rejected = build(&app).output().unwrap();
    assert!(
        String::from_utf8_lossy(&rejected.stderr).contains("object has no Cloth interface record")
    );
    failure(rejected, "rebuild prebuilt library 'Arithmetic'");
    run(&executable, 0, "42\n");
}

#[test]
fn prebuilt_library_must_match_the_returned_borrow() {
    let work = Directory::new("prebuilt borrowed result");
    let api = work.0.join("provider");
    let app = work.0.join("consumer");
    write(
        &api,
        "build.k",
        r#"project Slots { target library entry="src/api.co" }"#,
    );
    write(
        &app,
        "build.k",
        r#"project answer {
            dependency Slots path="../provider" prebuilt=#true
            target executable entry="src/main.co" { uses Slots }
        }"#,
    );
    write(
        &app,
        "src/main.co",
        "using Slots: pick, slot, fallback, read;\npub fn<int> main() { int a = 7; int b = 0; \
         *fallback(&a, &b) = 8; *pick(second = &b, first = &a) = 42; return read(slot(a, b)); }\n",
    );
    let provider = |result: &str, reference: &str, default: &str, qualifier: &str| {
        write(
            &api,
            "src/api.co",
            &format!(
                "pub fn<int*> pick(int* first, int* second) = {result};\n\
                 pub fn<int&> slot(int& first, int& second) = {reference};\n\
                 pub fn<int*> fallback(int* first, int* second, int* p ?: {default}) = p;\n\
                 pub fn<int> read({qualifier}int& n) = n;\n"
            ),
        );
    };
    provider("first", "first", "first", "");
    artifact(&mut build(&api));
    let executable = artifact(&mut build(&app));
    run(&executable, 42, "");
    provider("&*first", "first", "first", "");
    run(&artifact(&mut build(&app)), 42, "");

    for (result, reference, default, qualifier) in [
        ("second", "first", "first", ""),
        ("first", "second", "first", ""),
        ("first", "first", "second", ""),
        ("first", "first", "first", "final "),
    ] {
        provider(result, reference, default, qualifier);
        failure(
            build(&app).output().unwrap(),
            "rebuild prebuilt library 'Slots'",
        );
    }
    run(&executable, 42, "");
    provider("second", "first", "first", "");
    artifact(&mut build(&api));
    run(&artifact(&mut build(&app)), 8, "");
    provider("second", "second", "first", "");
    artifact(&mut build(&api));
    run(&artifact(&mut build(&app)), 42, "");
}

#[test]
fn prebuilt_library_must_match_the_returned_struct_layout() {
    let work = Directory::new("prebuilt struct");
    let api = work.0.join("provider");
    let app = work.0.join("consumer");
    write(
        &api,
        "build.k",
        r#"project geometry { target library entry="src/api.co" module="Geometry" }"#,
    );
    let point_api = |fields: &str, first: i32| {
        write(
            &api,
            "src/api.co",
            &format!(
                "pub typedef<struct> Point {{ {fields}; }}\npub fn<Point> origin() = {{{first}, 7}};\n"
            ),
        );
    };
    point_api("pub int x, pub int y", 42);
    write(
        &app,
        "build.k",
        r#"project picture {
            dependency Geometry path="../provider" prebuilt=#true
            target executable entry="src/main.co" { uses Geometry }
        }"#,
    );
    write(
        &app,
        "src/main.co",
        "using Geometry : origin;\npub fn<int> main() = origin().x;\n",
    );
    artifact(&mut build(&api));
    let executable = artifact(&mut build(&app));
    run(&executable, 42, "");

    // Equivalent field types let the consumer link the existing provider and receive its original value.
    point_api("pub int<32> x, pub int y", 99);
    run(&artifact(&mut build(&app)), 42, "");

    // Each changed API still type-checks the caller. Swapping x and y even preserves size and alignment.
    for fields in [
        "pub int x, pub int<64> y",
        "pub int x, pub unsigned int y",
        "pub int y, pub int x",
    ] {
        point_api(fields, 42);
        let rejected = build(&app).output().unwrap();
        assert!(
            String::from_utf8_lossy(&rejected.stderr)
                .contains("native interface for 'Geometry' differs from the checked source at function 'origin'")
        );
        failure(rejected, "rebuild prebuilt library 'Geometry'");
    }
    run(&executable, 42, "");
    artifact(&mut build(&api));
    run(&artifact(&mut build(&app)), 7, "");
}

#[test]
fn prebuilt_library_keeps_the_interfaces_of_its_native_dependencies() {
    let work = Directory::new("prebuilt dependency");
    let api = work.0.join("arithmetic");
    let adapter = work.0.join("adapter");
    let app = work.0.join("app");
    write(
        &api,
        "build.k",
        r#"project Arithmetic { target library entry="src/api.co" }"#,
    );
    let signature = "pub fn<int> diff(int left, int right) = left - right;\n";
    write(&api, "src/api.co", signature);
    write(
        &adapter,
        "build.k",
        r#"project Adapter {
        dependency Arithmetic path="../arithmetic"
        target library entry="src/api.co" { uses Arithmetic }
    }"#,
    );
    write(
        &adapter,
        "src/api.co",
        "using Arithmetic : diff;\npub fn<int> answer() = diff(left=43, right=1);\n",
    );
    write(
        &app,
        "build.k",
        r#"project app {
        dependency Adapter path="../adapter" prebuilt=#true
        target executable entry="src/main.co" { uses Adapter }
    }"#,
    );
    write(
        &app,
        "src/main.co",
        "using Adapter : answer;\npub fn<int> main() = answer();\n",
    );
    artifact(&mut build(&adapter));
    let executable = artifact(&mut build(&app));
    run(&executable, 42, "");

    // Only the old Adapter object still calls Arithmetic.
    write(&adapter, "src/api.co", "pub fn<int> answer() = 42;\n");
    write(
        &api,
        "src/api.co",
        &signature.replace("left, int right", "right, int left"),
    );
    let rejected = build(&app).output().unwrap();
    assert!(
        String::from_utf8_lossy(&rejected.stderr)
            .contains("native interface for 'Arithmetic' differs")
    );
    failure(rejected, "rebuild prebuilt library 'Adapter'");
    run(&executable, 42, "");
    artifact(&mut build(&adapter));
    run(&artifact(&mut build(&app)), 42, "");
}

#[test]
fn private_build_keeps_its_executable_after_another_build_publishes() {
    let work = Directory::new("private build");
    let project = work.0.join("project");
    write(
        &project,
        "build.k",
        r#"project "check" {
            output "shared"
            target "executable" entry="src/main.co"
        }"#,
    );
    write(&project, "src/main.co", "pub fn<int> main() = 42;\n");
    let private =
        artifact(build(&work.0).args(["--manifest-path", "project", "--output-dir", "stage 3"]));
    let shared_dir = project.join("shared");
    assert!(!shared_dir.exists());

    // Publish a different executable before the first caller reads its result.
    write(&project, "src/main.co", "pub fn<int> main() = 7;\n");
    let shared = artifact(&mut build(&project));
    let relative = shared.strip_prefix(shared_dir).unwrap();
    assert_eq!(private, work.0.join("stage 3").join(relative));
    run(&private, 42, "");
    run(&shared, 7, "");
}

#[test]
fn separate_objects_rebuild_and_preserve_the_previous_executable_on_failure() {
    let work = Directory::new("native projects π");
    let api = work.0.join("api");
    let app = work.0.join("app");
    write(&api, "src/api.co", API);
    write(&api, "src/offsets.co", OFFSETS);
    write(&app, "src/main.co", MAIN);
    write(&app, "src/offsets.co", "pub fn<int> offset() = 99;\n");
    write(
        &api,
        "build.k",
        r#"project "tools" {
        target "executable" entry="src/tool.co"
        target "library" entry="src/api.co" name="arithmetic-lib" module="Arithmetic"
    }"#,
    );
    let consumer = |prebuilt: bool| {
        format!(
            r#"project "answer" {{
        dependency "Arithmetic" path="../api" prebuilt=#{prebuilt}
        target "executable" entry="src/main.co" {{
            uses "Arithmetic"
        }}
    }}"#
        )
    };
    write(&app, "build.k", &consumer(true));
    failure(build(&app).output().unwrap(), "missing prebuilt library");
    let library = artifact(build(&api).arg("arithmetic-lib"));
    let executable = artifact(&mut build(&app));
    assert_eq!(
        library.parent().unwrap().file_name(),
        executable.parent().unwrap().file_name()
    );
    run(&executable, 42, "");

    fs::write(api.join("src/offsets.co"), "pub fn<int> offset() = 3;\n").unwrap();
    run(&artifact(&mut build(&app)), 42, "");
    artifact(build(&api).arg("arithmetic-lib"));
    run(&artifact(&mut build(&app)), 43, "");
    fs::write(api.join("src/offsets.co"), "pub fn<int> offset() = 4;\n").unwrap();
    write(&app, "build.k", &consumer(false));
    run(&artifact(&mut build(&app)), 44, "");

    let wrong = work.0.join("runtime");
    fs::create_dir_all(wrong.join("other-target")).unwrap();
    fs::write(wrong.join("other-target/libcloth_runtime.a"), []).unwrap();
    let target = executable
        .parent()
        .unwrap()
        .file_name()
        .unwrap()
        .to_str()
        .unwrap();
    failure(
        build(&app)
            .arg("--runtime-dir")
            .arg(&wrong)
            .output()
            .unwrap(),
        &format!("runtime for {target} was not found"),
    );
    run(&executable, 44, "");
    fs::write(
        app.join("src/main.co"),
        "using Arithmetic : adjust;\npub fn<int> main() = adjust(40);\n",
    )
    .unwrap();
    failure(build(&app).output().unwrap(), "'adjust' is private");
    run(&executable, 44, "");
}

#[test]
fn collections_project_links_the_packaged_runtime() {
    let work = Directory::new("collections");
    write(&work.0, "src/main.co", COLLECTIONS);
    write(
        &work.0,
        "build.k",
        r#"project "collections" {
        target "executable" entry="src/main.co"
        output "out"
    }"#,
    );
    let stdlib = Path::new(env!("CARGO_MANIFEST_DIR"))
        .parent()
        .unwrap()
        .join("Compiler/Stdlib/StandardLibrary/src");
    let path = artifact(build(&work.0).arg("--stdlib").arg(stdlib));
    assert!(
        path.canonicalize()
            .unwrap()
            .starts_with(work.0.canonicalize().unwrap().join("out"))
    );
    run(&path, 42, "40\n2\n");
}

#[test]
fn trigonometry_runs_on_the_selected_target() {
    let work = Directory::new("trigonometry");
    success(init(&work.0, &[]));
    write(
        &work.0,
        "src/main.co",
        include_str!("../../Compiler/Tests/Frontend/Driver/stdlib-math-trig.co"),
    );
    run(&artifact(&mut build(&work.0)), 0, "");
}

#[test]
fn rejects_a_cyclic_project_before_creating_output() {
    let work = Directory::new("cycle");
    for (root, name, other, path) in [
        (work.0.clone(), "Left", "Right", "right"),
        (work.0.join("right"), "Right", "Left", ".."),
    ] {
        write(&root, "src/api.co", "pub fn<int> value() = 7;\n");
        write(
            &root,
            "build.k",
            &format!(
                r#"project "{name}" {{
            dependency "{other}" path="{path}"
            target "library" entry="src/api.co" {{
                uses "{other}"
            }}
        }}"#
            ),
        );
    }
    failure(
        build(&work.0).output().unwrap(),
        "cyclic project dependency",
    );
    assert!(!work.0.join("build").exists());
}

#[test]
fn transitive_libraries_keep_identical_signatures_in_their_own_modules() {
    let work = Directory::new("module boundaries");
    let cases = [
        ("Left", "pub fn<int> value() = 40;\n", None),
        ("Right", "pub fn<int> value() = 2;\n", None),
        (
            "First",
            "using Left : value;\npub fn<int> first() = value();\n",
            Some("Left"),
        ),
        (
            "Second",
            "using Right : value;\npub fn<int> second() = value();\n",
            Some("Right"),
        ),
    ];
    for (name, source, dependency) in cases {
        let dir = work.0.join(name);
        write(&dir, "src/api.co", source);
        let mut manifest = format!("project \"{name}\" {{\n");
        if let Some(other) = dependency {
            manifest += &format!("dependency \"{other}\" path=\"../{other}\"\n");
            manifest +=
                &format!("target \"library\" entry=\"src/api.co\" {{\nuses \"{other}\"\n}}\n");
        } else {
            manifest += "target \"library\" entry=\"src/api.co\"\n";
        }
        write(&dir, "build.k", &(manifest + "}\n"));
    }
    write(
        &work.0,
        "src/main.co",
        "using First : first;\nusing Second : second;\npub fn<int> main() = first() + second();\n",
    );
    write(
        &work.0,
        "build.k",
        r#"project "sum" {
        dependency "First" path="First/build.k"
        dependency "Second" path="Second"
        target "executable" entry="src/main.co" {
            uses "First"
            uses "Second"
        }
    }"#,
    );
    run(&artifact(&mut build(&work.0)), 42, "");
}

#[test]
fn sibling_modules_supply_an_executable_and_a_named_library() {
    let work = Directory::new("two modules");
    let root = work.0.join("calculator");
    write(
        &root,
        "build.k",
        r#"project "calculator" version="0.1.0" {
        include "Console"
        include "Arithmetic"
        target "executable" entry="Console/src/main.co"
        target "library" name="arithmetic-lib" module="Arithmetic"
    }"#,
    );
    write(
        &root,
        "Console/module.k",
        "module \"Console\" {\nuses \"Arithmetic\"\n}",
    );
    write(&root, "Console/src/main.co", MAIN);
    write(
        &root,
        "Arithmetic/module.k",
        "module \"Arithmetic\" api=\"src/api.co\"",
    );
    write(&root, "Arithmetic/src/api.co", API);
    write(&root, "Arithmetic/src/offsets.co", OFFSETS);

    let executable = artifact(&mut build(&root));
    assert_eq!(executable.file_stem().unwrap(), "calculator");
    run(&executable, 42, "");
    let library =
        artifact(build(&work.0).args(["arithmetic-lib", "--manifest-path", "calculator/build.k"]));
    assert_eq!(library.file_name().unwrap(), "arithmetic-lib.o");

    write(
        &root,
        "build.k",
        "project \"calculator\" {\ninclude \"Arithmetic\"\ntarget \"library\" module=\"Arithmetic\"\n}",
    );
    assert_eq!(
        artifact(&mut build(&root)).file_name().unwrap(),
        "calculator.o"
    );
}

#[test]
fn root_sources_can_add_targets_and_import_a_local_module() {
    let work = Directory::new("root sources");
    write(&work.0, "src/main.co", "pub fn<int> main() = 7;\n");
    write(
        &work.0,
        "build.k",
        "project \"hello\" {\ntarget \"executable\" entry=\"src/main.co\"\n}",
    );
    run(&artifact(&mut build(&work.0)), 7, "");

    write(
        &work.0,
        "Arithmetic/module.k",
        "module \"Arithmetic\" api=\"src/api.co\"",
    );
    write(&work.0, "Arithmetic/src/api.co", API);
    write(&work.0, "Arithmetic/src/offsets.co", OFFSETS);
    write(&work.0, "src/inspect.co", MAIN);
    write(
        &work.0,
        "build.k",
        r#"project "hello" {
        include "Arithmetic"
        target "executable" entry="src/main.co"
        target "executable" name="inspect" entry="src/inspect.co" {
            uses "Arithmetic"
        }
    }"#,
    );
    run(&artifact(&mut build(&work.0)), 7, "");
    run(&artifact(build(&work.0).arg("inspect")), 42, "");
}

#[test]
fn manifest_errors_identify_the_declaration_before_building() {
    let work = Directory::new("manifest diagnostics");
    write(&work.0, "src/main.co", "pub fn<int> main() = 0;\n");
    write(&work.0, "outside.co", "pub fn<int> main() = 1;\n");
    write(&work.0, "Reserved/module.k", "\n  module \"_\"\n");
    let cases = [
        (
            "bootstrap-seed \"../other\"",
            "build.k:2:5: bootstrap-seed requires a project-relative file",
        ),
        (
            "bootstrap-seed \"one\"\n    bootstrap-seed \"two\"",
            "build.k:3:5: duplicate bootstrap-seed",
        ),
        (
            "targt \"executable\"",
            "build.k:2:5: unknown project node 'targt'",
        ),
        (
            "target \"object\" entry=\"src/main.co\"",
            "build.k:2:5: unknown target kind 'object'",
        ),
        (
            "target library module=\"fn\" entry=\"src/main.co\"",
            "build.k:2:5: module name 'fn' must be a Cloth identifier",
        ),
        (
            "target executable entry=\"src/main.co\" {\n        uses \"return\"\n    }",
            "build.k:3:9: module name 'return' must be a Cloth identifier",
        ),
        (
            "dependency \"int\" path=\"../provider\"\n    target executable entry=\"src/main.co\"",
            "build.k:2:5: module name 'int' must be a Cloth identifier",
        ),
        (
            "include \"Reserved\"\n    target executable entry=\"src/main.co\"",
            "module.k:2:3: module name '_' must be a Cloth identifier",
        ),
        (
            "target \"executable\" entry=\"src/main.co\" entry=\"outside.co\"",
            "duplicate property 'entry'",
        ),
        (
            "target \"executable\" entry=\"src/main.co\"\n    target \"library\" entry=\"src/main.co\"",
            "duplicate target name 'test'",
        ),
        (
            "target \"executable\" entry=\"src/../outside.co\"",
            "outside the project and included module src directories",
        ),
        (
            "target \"executable\" entry=\"src/main.co\" {\nuses \"Missing\"\n}",
            "unknown module 'Missing'",
        ),
        (
            "target \"executable\" entry=\"src/main.co\"\ninclude \"Missing\"",
            "module.k",
        ),
        (
            "target \"library\" name=\"one\" module=\"One\" entry=\"src/main.co\"\ntarget \"library\" name=\"two\" module=\"Two\" entry=\"src/main.co\"",
            "available targets: one, two",
        ),
        ("target \"executable\" entry=\"unterminated", "build.k:2:"),
        (
            "dependency \"Local\" path=\"../provider\"\ntarget \"library\" module=\"Local\" entry=\"src/main.co\"",
            "local module and dependency both supply 'Local'",
        ),
    ];
    for (body, expected) in cases {
        write(
            &work.0,
            "build.k",
            &format!("project \"test\" {{\n    {body}\n}}\n"),
        );
        let output = build(&work.0)
            .args(["--compiler", "./missing-compiler"])
            .output()
            .unwrap();
        assert!(output.stdout.is_empty());
        failure(output, expected);
        assert!(!work.0.join("build").exists());
    }
    for folder in ["First", "Second"] {
        write(
            &work.0,
            &format!("{folder}/module.k"),
            "module \"Repeated\"",
        );
        write(
            &work.0,
            &format!("{folder}/src/api.co"),
            "pub fn<int> value() = 0;\n",
        );
    }
    write(
        &work.0,
        "build.k",
        "project \"test\" {\ninclude \"First\"\ninclude \"Second\"\ntarget \"executable\" entry=\"src/main.co\"\n}",
    );
    failure(
        build(&work.0).output().unwrap(),
        "duplicate module 'Repeated'",
    );
    write(
        &work.0,
        "First/module.k",
        "module \"First\" {\u{2028}    uses \"Missing\"\r\n}",
    );
    write(
        &work.0,
        "build.k",
        "project \"test\" {\ninclude \"First\"\ntarget \"executable\" entry=\"First/src/api.co\"\n}",
    );
    failure(
        build(&work.0).output().unwrap(),
        "module.k:2:5: unknown module 'Missing'",
    );
    let (name, second_target) = if cfg!(windows) {
        (
            "sample",
            r#"target "executable" name="SAMPLE" entry="src/main.co""#,
        )
    } else {
        (
            "sample.o",
            r#"target "library" name="sample" module="Sample" entry="src/main.co""#,
        )
    };
    write(
        &work.0,
        "build.k",
        &format!(
            "project \"{name}\" {{\ntarget \"executable\" entry=\"src/main.co\"\n{second_target}\n}}"
        ),
    );
    failure(build(&work.0).output().unwrap(), "same output filename");
}
