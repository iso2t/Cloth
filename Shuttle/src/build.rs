// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/shuttle/Build.rst
// See Documentation/shuttle/Toolchain.rst

use crate::interface::Interfaces;
use crate::manifest::Kind;
use crate::project::{self, Graph, Project};
use crate::staging::{Staging, read_published};
use crate::{Action, Options, Result};
use std::collections::{BTreeMap, BTreeSet};
use std::env;
use std::ffi::OsString;
use std::fs;
use std::path::{Path, PathBuf};
use std::process::{self, Command};

fn executable(path: &Path) -> Option<PathBuf> {
    if path.is_file() {
        return Some(path.to_owned());
    }
    if cfg!(windows) && path.extension().is_none() {
        let candidate = path.with_extension("exe");
        if candidate.is_file() {
            return Some(candidate);
        }
    }
    None
}

fn find_compiler(name: &Path) -> Result<PathBuf> {
    let found = if name.components().count() > 1 {
        executable(name)
    } else {
        env::var_os("PATH")
            .and_then(|path| env::split_paths(&path).find_map(|dir| executable(&dir.join(name))))
            .or_else(|| executable(&env::current_exe().ok()?.parent()?.join(name)))
    };
    let path = found.ok_or_else(|| format!("cannot find Cloth compiler '{}'", name.display()))?;
    Ok(dunce::canonicalize(path)?)
}

fn checked(command: &mut Command) -> Result<()> {
    let program = command.get_program().to_string_lossy().into_owned();
    let status = command
        .status()
        .map_err(|error| format!("{program}: {error}"))?;
    if !status.success() {
        return Err(format!("{program} exited with {status}").into());
    }
    Ok(())
}

struct Toolchain {
    compiler: PathBuf,
    linker: PathBuf,
    runtime: PathBuf,
    stdlib: Option<PathBuf>,
    bits: Option<String>,
}

impl Toolchain {
    fn resolve(options: Options, graph: &Graph, root: usize) -> Result<Self> {
        let compiler = match (options.compiler, graph.bootstrap_seed(root)) {
            (Some(path), _) => find_compiler(&path)?,
            (None, Some(relative)) => {
                let directory = graph.projects[root].manifest.parent().unwrap();
                let path = directory.join(relative);
                let seed = executable(&path).ok_or_else(|| {
                    format!(
                        "missing bootstrap seed '{}'. Install the seed or pass --compiler PATH",
                        path.display()
                    )
                })?;
                let seed = dunce::canonicalize(seed)?;
                if !seed.starts_with(directory) {
                    return Err(format!(
                        "bootstrap seed '{}' resolves outside the project",
                        path.display()
                    )
                    .into());
                }
                seed
            }
            (None, None) => find_compiler(Path::new("cloth"))?,
        };
        let runtime = options
            .runtime
            .unwrap_or_else(|| compiler.parent().unwrap().join("lib/cloth"));
        Ok(Self {
            compiler,
            linker: options.linker,
            runtime,
            stdlib: options.stdlib,
            bits: options.bits,
        })
    }
}

fn compiler(options: &Toolchain) -> Command {
    let mut command = Command::new(&options.compiler);
    if let Some(bits) = &options.bits {
        command.args(["--target-bits", bits]);
    }
    command
}

fn binding_path(scratch: &Path, index: usize, prebuilt: bool, module: &str) -> PathBuf {
    let group = if prebuilt { "prebuilt" } else { "source" };
    scratch
        .join(format!("{group}-{index}"))
        .join(format!("module-{module}.co"))
}

fn entry(project: &Project, scratch: &Path, index: usize, prebuilt: bool) -> PathBuf {
    project
        .entry
        .clone()
        .unwrap_or_else(|| binding_path(scratch, index, prebuilt, &project.module))
}

fn register_sources(
    command: &mut Command,
    project: &Project,
    scratch: &Path,
    index: usize,
    prebuilt: bool,
    external: bool,
) {
    for binding in &project.native.bindings {
        if binding.name == project.module && project.entry.is_none() {
            continue;
        }
        let mut arg = OsString::new();
        if external {
            arg.push(&project.module);
            arg.push(".");
        }
        arg.push(&binding.name);
        arg.push("=");
        arg.push(binding_path(scratch, index, prebuilt, &binding.name));
        command.arg("--source-module").arg(arg);
    }
}

fn compile(
    options: &Toolchain,
    graph: &Graph,
    index: usize,
    scratch: &Path,
    output: &Path,
) -> Result<()> {
    let project = &graph.projects[index];
    let mut command = compiler(options);
    command
        .arg("--src")
        .arg(entry(project, scratch, index, false));
    register_sources(&mut command, project, scratch, index, false, false);
    match project.kind {
        Kind::Library => {
            command.args(["--kind", "library", "--module-name", &project.module]);
        }
        Kind::Executable => {
            command.args(["--kind", "executable"]);
            if project.dependencies.values().any(|&prebuilt| prebuilt) {
                command.arg("--record-extern-interfaces");
            }
        }
    }
    if let Some(stdlib) = &options.stdlib {
        command.arg("--stdlib").arg(stdlib);
    }
    for (&index, &prebuilt) in &project.dependencies {
        let library = &graph.projects[index];
        // A source path to the same provider can win in the enclosing executable.
        let prebuilt = prebuilt && graph.prebuilt.contains(&index);
        let mut binding = OsString::from(&library.module);
        binding.push("=");
        binding.push(entry(library, scratch, index, prebuilt));
        command.arg("--extern").arg(binding);
        register_sources(&mut command, library, scratch, index, prebuilt, true);
    }
    for dir in &project.native.include_dirs {
        command.arg("--c-include").arg(dir);
    }
    for src in &project.native.sources {
        command.arg("--c-source").arg(src);
    }
    checked(command.arg("--emit-object").arg(output))
}

fn target(options: &Toolchain) -> Result<String> {
    let output = compiler(options)
        .arg("--print-target")
        .stderr(process::Stdio::inherit())
        .output()
        .map_err(|err| format!("{}: {err}", options.compiler.display()))?;
    if !output.status.success() {
        return Err("the Cloth compiler could not identify its target".into());
    }
    let triple = std::str::from_utf8(&output.stdout)?.trim();
    if triple.is_empty()
        || !triple
            .bytes()
            .all(|b| b.is_ascii_alphanumeric() || b"-_.".contains(&b))
        || !triple.contains('-')
    {
        return Err(format!("invalid compiler target '{triple}'").into());
    }
    Ok(triple.into())
}

// Native linkers can interpret path arguments through the Windows ANSI code page.
// Pass ASCII filenames in a native working directory and keep published inputs intact.
fn link_input(source: &Path, directory: &Path, name: &str) -> Result<()> {
    let staged = directory.join(name);
    if source != staged && fs::hard_link(source, &staged).is_err() {
        fs::copy(source, &staged)
            .map_err(|error| format!("staging {}: {error}", source.display()))?;
    }
    Ok(())
}

struct LibraryInput<'a> {
    project: &'a Project,
    object: PathBuf,
    prebuilt: bool,
}

fn stage_prebuilts(
    graph: &Graph,
    target: &str,
    needed: bool,
    scratch: &Path,
) -> Result<BTreeSet<PathBuf>> {
    let mut directories = BTreeMap::<PathBuf, Vec<usize>>::new();
    for &index in &graph.prebuilt {
        let output = &graph.projects[index].output;
        let root = if output.is_dir() {
            dunce::canonicalize(output)?
        } else {
            output.clone()
        };
        directories
            .entry(root.join(target))
            .or_default()
            .push(index);
    }
    let mut inputs = BTreeSet::new();
    for (directory, indices) in directories {
        // Copy the entire set from this publication under one lock. Release it
        // before opening another provider or starting a compiler or linker.
        let _lock = read_published(&directory)?;
        for index in indices {
            let project = &graph.projects[index];
            for binding in &project.native.bindings {
                let source = directory.join(project.binding_name(&binding.name));
                let copy = binding_path(scratch, index, true, &binding.name);
                fs::create_dir_all(copy.parent().unwrap())?;
                fs::copy(&source, copy).map_err(|e| format!("reading generated API {} for prebuilt '{}': {e}. Rebuild or distribute the provider's generated source", source.display(), project.module))?;
                inputs.insert(dunce::canonicalize(source)?);
            }
            let path = project.artifact(target);
            if path.is_file() {
                inputs.insert(dunce::canonicalize(&path)?);
                if needed {
                    fs::copy(&path, scratch.join(format!("prebuilt-{index}.o")))
                        .map_err(|e| format!("reading prebuilt library {}: {e}", path.display()))?;
                }
            } else if needed {
                return Err(format!(
                    "missing prebuilt library for {target} at {}",
                    path.display()
                )
                .into());
            }
        }
    }
    Ok(inputs)
}

impl LibraryInput<'_> {
    fn stage(&self, interfaces: Option<&Interfaces>, directory: &Path, name: &str) -> Result<()> {
        let Some(expected) = interfaces else {
            return link_input(&self.object, directory, name);
        };
        let bytes = fs::read(&self.object)
            .map_err(|error| format!("reading {}: {error}", self.object.display()))?;
        expected
            .check_library(&self.project.module, &bytes)
            .map_err(|error| {
                if self.prebuilt {
                    format!(
                        "{error}. Please rebuild prebuilt library '{}' (target '{}' in {}).",
                        self.project.module,
                        self.project.name,
                        self.project.manifest.display()
                    )
                } else {
                    format!(
                        "{error} while building source library '{}'",
                        self.project.module
                    )
                }
            })?;
        link_input(&self.object, directory, name)
    }
}

fn link<'a>(
    options: &Toolchain,
    target: &str,
    libraries: &[LibraryInput],
    archives: impl Iterator<Item = &'a PathBuf>,
    entry: &Path,
    output: &Path,
) -> Result<()> {
    let archive = options.runtime.join(target).join("libcloth_runtime.a");
    if !archive.is_file() {
        return Err(format!(
            "runtime for {target} was not found at {}",
            archive.display()
        )
        .into());
    }
    let directory = output.parent().unwrap();
    let linker = if options.linker.components().count() > 1 {
        std::path::absolute(&options.linker)?
    } else {
        options.linker.clone()
    };
    let mut command = Command::new(linker);
    command.current_dir(directory);
    match target.split('-').next() {
        Some("x86_64" | "amd64") => {
            command.arg("-m64");
        }
        Some("i386" | "i486" | "i586" | "i686") => {
            command.arg("-m32");
        }
        _ => {}
    }
    let entry_bytes = if libraries.iter().any(|library| library.prebuilt) {
        Some(fs::read(entry)?)
    } else {
        None
    };
    let interfaces = entry_bytes.as_deref().map(Interfaces::read).transpose()?;
    for (id, library) in libraries.iter().enumerate() {
        let name = format!("{id}.o");
        library.stage(interfaces.as_ref(), directory, &name)?;
        command.arg(name);
    }
    link_input(entry, directory, "main.o")?;
    command.arg("main.o");
    command.args(archives.map(|name| Path::new("..").join(name)));
    link_input(&archive, directory, "libcloth_runtime.a")?;
    command.arg("libcloth_runtime.a");
    if target.contains("mingw") || target.contains("windows") {
        command.arg("-lshell32");
    } else {
        command.arg("-lm");
    }
    checked(command.arg("-o").arg(output.file_name().unwrap()))
}

pub struct Artifact {
    pub path: PathBuf,
    pub directory: PathBuf,
}

pub fn project(mut options: Options, action: Action) -> Result<Artifact> {
    let manifest = match options.manifest.take() {
        None => project::enclosing_manifest(Path::new("."))?,
        Some(path) if action == Action::Run && path.is_dir() => project::enclosing_manifest(&path)?,
        Some(path) => path,
    };
    let (mut graph, root) = Graph::load(&manifest, options.target.as_deref(), action)?;
    if let Some(directory) = options.output_dir.take() {
        // Only the selected build target is published. Prebuilt providers
        // still resolve their inputs relative to their own manifests.
        graph.projects[root].output = directory;
    }
    let options = Toolchain::resolve(options, &graph, root)?;
    let target = target(&options)?;
    let selected = &graph.projects[root];
    let path = selected.artifact(&target);
    drop(read_published(path.parent().unwrap())?);
    let staging = Staging::create(path.parent().unwrap())?;
    let mut native_inputs = stage_prebuilts(
        &graph,
        &target,
        action == Action::Run || selected.kind == Kind::Executable,
        &staging.path,
    )?;
    // Publishing a target must never replace the compiler that built it.
    native_inputs.insert(options.compiler.clone());
    let mut api_sources = graph.sources.clone();
    for &index in &graph.sources {
        api_sources.extend(graph.projects[index].dependencies.iter().filter_map(
            |(&i, &prebuilt)| (!prebuilt || !graph.prebuilt.contains(&i)).then_some(i),
        ));
    }
    for index in api_sources {
        let project = &graph.projects[index];
        for binding in &project.native.bindings {
            let path = binding_path(&staging.path, index, false, &binding.name);
            fs::create_dir_all(path.parent().unwrap())?;
            let headers =
                crate::bindings::generate(binding, &project.native.include_dirs, &target, &path)
                    .map_err(|e| {
                        format!("{}: generating '{}': {e}", binding.location, binding.name)
                    })?;
            native_inputs.extend(headers);
        }
    }
    graph.check_destinations(&target, &native_inputs)?;
    let object = |index: usize| staging.path.join(format!("{index}.o"));
    for &index in &graph.sources {
        compile(&options, &graph, index, &staging.path, &object(index))?;
    }
    let archives = crate::archive::stage(&graph, &target, &object(root), &staging.path)?;

    let mut outputs = Vec::new();
    for &index in &graph.targets {
        let project = &graph.projects[index];
        let artifact = project.artifact(&target);
        let output = match project.kind {
            Kind::Library => object(index),
            Kind::Executable => {
                let directory = staging.path.join(format!("link-{index}"));
                fs::create_dir(&directory)?;
                let output = directory.join("output").with_extension(
                    artifact
                        .extension()
                        .filter(|ext| *ext == "exe")
                        .unwrap_or_default(),
                );
                let mut libraries = Vec::new();
                for (&dependency, &prebuilt) in &project.dependencies {
                    let library = &graph.projects[dependency];
                    libraries.push(LibraryInput {
                        project: library,
                        object: if prebuilt {
                            staging.path.join(format!("prebuilt-{dependency}.o"))
                        } else {
                            object(dependency)
                        },
                        prebuilt,
                    });
                }
                // Graph indices put dependencies first. A static linker needs the
                // reverse order so references from one archive can pull from the next.
                let link_archives = std::iter::once(&index)
                    .chain(project.dependencies.keys().rev())
                    .flat_map(|&owner| &archives[owner]);
                link(
                    &options,
                    &target,
                    &libraries,
                    link_archives,
                    &object(index),
                    &output,
                )?;
                output
            }
        };
        if !output.is_file() {
            return Err(format!("no staged file for {}", artifact.display()).into());
        }
        outputs.push((output, artifact));
        for binding in &project.native.bindings {
            outputs.push((
                binding_path(&staging.path, index, false, &binding.name),
                project
                    .output
                    .join(&target)
                    .join(project.binding_name(&binding.name)),
            ));
        }
    }
    staging.publish(&selected.output, &outputs)?;
    Ok(Artifact {
        path,
        directory: selected.manifest.parent().unwrap().to_owned(),
    })
}
