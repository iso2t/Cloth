// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/shuttle/Dependencies.rst
// See Documentation/shuttle/Targets.rst

use crate::manifest::{Kind, Manifest, Module, NativeC, Target, Uses};
use crate::{Action, Result};
use std::collections::{BTreeMap, BTreeSet};
use std::path::{Component, Path, PathBuf};
use std::rc::Rc;
use std::{fs, io::ErrorKind};
use unicode_normalization::UnicodeNormalization;

pub struct Project {
    pub manifest: PathBuf,
    pub name: String,
    pub module: String,
    pub kind: Kind,
    // A library without a handwritten entry uses the bindings with its module name.
    pub entry: Option<PathBuf>,
    pub native: NativeC,
    pub output: PathBuf,
    // A target links a prebuilt object only if every path to that dependency requests it.
    pub dependencies: BTreeMap<usize, bool>,
}

impl Kind {
    fn artifact_name(self, name: &str, target: &str) -> String {
        match self {
            Self::Library => format!("{name}.o"),
            Self::Executable if target.contains("windows") || target.contains("mingw") => {
                format!("{name}.exe")
            }
            Self::Executable => name.to_owned(),
        }
    }
}

impl Project {
    pub fn binding_name(&self, module: &str) -> String {
        binding_name(&self.name, module)
    }

    pub fn artifact(&self, target: &str) -> PathBuf {
        self.output
            .join(target)
            .join(self.kind.artifact_name(&self.name, target))
    }

    fn add_dependency(&mut self, index: usize, prebuilt: bool) {
        *self.dependencies.entry(index).or_insert(true) &= prebuilt;
    }
}

fn binding_name(target: &str, module: &str) -> String {
    format!("{target}.{module}.co")
}

fn canonical(path: &Path) -> Result<PathBuf> {
    dunce::canonicalize(path).map_err(|error| format!("{}: {error}", path.display()).into())
}

pub fn enclosing_manifest(directory: &Path) -> Result<PathBuf> {
    let directory = canonical(directory)?;
    for dir in directory.ancestors() {
        let path = dir.join("build.k");
        match fs::symlink_metadata(&path) {
            Ok(_) => return canonical(&path),
            Err(e) if e.kind() == ErrorKind::NotFound => continue,
            Err(e) => return Err(format!("{}: {e}", path.display()).into()),
        }
    }
    Err(format!("no build.k in {} or its parents", directory.display()).into())
}

fn source_file(directory: &Path, relative: &Path) -> Result<PathBuf> {
    if relative
        .components()
        .any(|c| matches!(c, Component::Prefix(_) | Component::RootDir))
    {
        return Err(format!(
            "entry '{}' must be relative to {}",
            relative.display(),
            directory.display()
        )
        .into());
    }
    let path = canonical(&directory.join(relative))?;
    if !path.is_file() {
        return Err(format!("entry '{}' must be a file", path.display()).into());
    }
    Ok(path)
}

struct IncludedModule {
    manifest: PathBuf,
    directory: PathBuf,
    root: PathBuf,
    definition: Module,
}

struct Package {
    path: PathBuf,
    directory: PathBuf,
    root: Option<PathBuf>,
    manifest: Manifest,
    modules: BTreeMap<String, IncludedModule>,
    // An external project can consume only a library that has a build target.
    libraries: BTreeMap<String, String>,
}

pub fn check_new_module(path: &Path, name: &str) -> Result<()> {
    let package = Package::read(path)?;
    if package.modules.contains_key(name)
        || package.libraries.contains_key(name)
        || package.manifest.dependencies.contains_key(name)
    {
        return Err(format!("{}: module name '{name}' is already in use", path.display()).into());
    }
    Ok(())
}

#[derive(Clone, PartialEq, Eq, PartialOrd, Ord)]
enum Unit {
    Target(String),
    LocalModule(String),
}

impl Unit {
    fn name(&self) -> &str {
        match self {
            Self::Target(name) | Self::LocalModule(name) => name,
        }
    }
}

impl Package {
    fn source_owner(&self, entry: &Path) -> Option<&IncludedModule> {
        self.modules.values().find(|m| entry.starts_with(&m.root))
    }

    fn read(path: &Path) -> Result<Self> {
        let directory = path
            .parent()
            .ok_or("a manifest requires a parent directory")?
            .to_owned();
        let manifest = Manifest::read(path)?;
        let root = directory.join("src");
        let root = root.is_dir().then(|| canonical(&root)).transpose()?;
        let mut modules: BTreeMap<String, IncludedModule> = BTreeMap::new();
        for include in &manifest.includes {
            let directory = directory.join(include);
            let file = canonical(&directory.join("module.k"))?;
            let definition = Module::read(&file)?;
            let name = definition.name.clone();
            if let Some(previous) = modules.get(&name) {
                return Err(format!(
                    "{}: duplicate module '{name}' (first declared at {})",
                    definition.location, previous.definition.location
                )
                .into());
            }
            let root = directory.join("src");
            let generated_api = definition
                .settings
                .native
                .bindings
                .iter()
                .any(|b| b.name == name);
            let root = if root.is_dir() {
                canonical(&root)?
            } else {
                root
            };
            if !root.is_dir() && !(definition.api.is_none() && generated_api) {
                return Err(format!(
                    "module source root '{}' must be a directory",
                    root.display()
                )
                .into());
            }
            modules.insert(
                name,
                IncludedModule {
                    manifest: file,
                    directory,
                    root,
                    definition,
                },
            );
        }

        let mut libraries = BTreeMap::new();
        for (name, target) in &manifest.targets {
            if let Some(module) = &target.module {
                if let Some(previous) = libraries.insert(module.clone(), name.clone()) {
                    return Err(format!(
                        "{}: targets '{previous}' and '{name}' both export module '{module}'",
                        path.display()
                    )
                    .into());
                }
                if target.entry.is_some() && modules.contains_key(module) {
                    return Err(format!(
                        "{}: library entry and included module both supply '{module}'",
                        path.display()
                    )
                    .into());
                }
                if target.entry.is_none()
                    && !modules.contains_key(module)
                    && !target
                        .settings
                        .native
                        .bindings
                        .iter()
                        .any(|b| &b.name == module)
                {
                    return Err(format!(
                        "{}: target '{name}' refers to unknown module '{module}'",
                        path.display()
                    )
                    .into());
                }
            }
        }
        for name in manifest.dependencies.keys() {
            if modules.contains_key(name) || libraries.contains_key(name) {
                return Err(format!(
                    "{}: local module and dependency both supply '{name}'",
                    path.display()
                )
                .into());
            }
        }
        Ok(Self {
            path: path.into(),
            directory,
            root,
            manifest,
            modules,
            libraries,
        })
    }

    fn select(&self, requested: Option<&str>, action: Action) -> Result<Unit> {
        let targets = &self.manifest.targets;
        let choices: Vec<_> = targets
            .iter()
            .filter(|(_, target)| action == Action::Build || target.kind == Kind::Executable)
            .map(|(name, _)| name.as_str())
            .collect();
        let default = self
            .manifest
            .default_target
            .as_deref()
            .filter(|n| choices.contains(n));
        let name = requested.or(default).or(match choices.as_slice() {
            [only] => Some(*only),
            _ => None,
        });
        if let Some(name) = name {
            if choices.contains(&name) {
                return Ok(Unit::Target(name.into()));
            }
            if targets.contains_key(name) {
                return Err(
                    format!("{}: target '{name}' is a library", self.path.display()).into(),
                );
            }
        }
        if choices.is_empty() {
            return Err(
                format!("{}: project has no executable targets", self.path.display()).into(),
            );
        }
        let (kind, prompt) = match action {
            Action::Build => ("target", "select a target"),
            Action::Run => ("executable", "select an executable with --target NAME"),
        };
        let reason = requested.map_or_else(
            || prompt.to_owned(),
            |name| format!("unknown {kind} '{name}'"),
        );
        Err(format!(
            "{}: {reason}; available {kind}s: {}",
            self.path.display(),
            choices.join(", ")
        )
        .into())
    }

    fn resolve(&self, unit: &Unit) -> Result<(Project, Uses)> {
        let target = match unit {
            Unit::Target(name) => self.manifest.targets[name].clone(),
            Unit::LocalModule(name) => Target {
                kind: Kind::Library,
                module: Some(name.clone()),
                entry: None,
                settings: Default::default(),
            },
        };
        let mut settings = target.settings;
        let module = target.module.unwrap_or_default();
        let entry = if let Some(relative) = target.entry {
            let file = source_file(&self.directory, &relative)?;
            if let Some(owner) = self.source_owner(&file) {
                settings.include(&owner.definition.settings);
            } else if !self
                .root
                .as_ref()
                .is_some_and(|root| file.starts_with(root))
            {
                return Err(format!(
                    "{}: entry '{}' is outside the project and included module src directories",
                    self.path.display(),
                    relative.display()
                )
                .into());
            }
            Some(file)
        } else if let Some(owner) = self.modules.get(&module) {
            settings.include(&owner.definition.settings);
            owner
                .definition
                .api
                .as_ref()
                .map(|api| -> Result<PathBuf> {
                    let file = source_file(&owner.directory, api)?;
                    if !file.starts_with(&owner.root) {
                        return Err(format!(
                            "{}: api '{}' is outside the module src directory",
                            owner.manifest.display(),
                            api.display()
                        )
                        .into());
                    }
                    Ok(file)
                })
                .transpose()?
        } else {
            None
        };
        let mut names = BTreeMap::new();
        for binding in &settings.native.bindings {
            if let Some(previous) = names.insert(&binding.name, &binding.location) {
                return Err(format!(
                    "{}: duplicate generated module '{}' (first declared at {previous})",
                    binding.location, binding.name
                )
                .into());
            }
            if let Some(path) = entry.as_ref().filter(|_| binding.name == module) {
                return Err(format!(
                    "{}: generated module '{}' conflicts with {}",
                    binding.location,
                    binding.name,
                    path.display()
                )
                .into());
            }
            if (self.modules.contains_key(&binding.name)
                || self.libraries.contains_key(&binding.name)
                || self.manifest.dependencies.contains_key(&binding.name))
                && binding.name != module
            {
                let other = self
                    .modules
                    .get(&binding.name)
                    .map(|m| m.definition.location.clone())
                    .unwrap_or_else(|| self.path.display().to_string());
                return Err(format!(
                    "{}: generated module '{}' conflicts with a module in {other}",
                    binding.location, binding.name
                )
                .into());
            }
        }
        let root = entry
            .as_deref()
            .and_then(Path::parent)
            .or_else(|| self.modules.get(&module).map(|m| m.root.as_path()))
            .or(self.root.as_deref());
        if let Some(root) = root.filter(|p| !names.is_empty() && p.is_dir()) {
            for file in fs::read_dir(root)? {
                let path = file?.path();
                if !matches!(
                    path.extension().and_then(|e| e.to_str()),
                    Some("co" | "clib")
                ) {
                    continue;
                }
                let Some(stem) = path.file_stem().and_then(|s| s.to_str()) else {
                    continue;
                };
                let name: String = stem.nfc().collect();
                if let Some(origin) = names.get(&name).filter(|_| path.is_file()) {
                    return Err(format!(
                        "{origin}: generated module '{name}' conflicts with {}",
                        path.display()
                    )
                    .into());
                }
            }
        }
        if entry.is_none() && !names.contains_key(&module) {
            let origin = self
                .modules
                .get(&module)
                .map_or(&self.path, |owner| &owner.manifest);
            return Err(format!(
                "{}: module '{module}' requires an api for library use",
                origin.display()
            )
            .into());
        }
        let project = Project {
            manifest: self.path.clone(),
            name: unit.name().into(),
            kind: target.kind,
            module,
            entry,
            native: settings.native,
            output: self.directory.join(&self.manifest.output),
            dependencies: BTreeMap::new(),
        };
        Ok((project, settings.uses))
    }
}

type Key = (PathBuf, Unit);

#[derive(Default)]
pub struct Graph {
    pub projects: Vec<Project>,
    pub targets: Vec<usize>,
    pub sources: BTreeSet<usize>,
    pub prebuilt: BTreeSet<usize>,
    packages: BTreeMap<PathBuf, Rc<Package>>,
    loaded: BTreeMap<Key, usize>,
    visiting: BTreeSet<Key>,
    inputs: BTreeSet<PathBuf>,
}

impl Graph {
    fn package(&mut self, path: &Path) -> Result<Rc<Package>> {
        let file = if path.is_dir() {
            canonical(&path.join("build.k"))?
        } else {
            canonical(path)?
        };
        if let Some(package) = self.packages.get(&file) {
            return Ok(Rc::clone(package));
        }
        let package = Rc::new(Package::read(&file)?);
        self.inputs.insert(file.clone());
        self.inputs
            .extend(package.modules.values().map(|m| m.manifest.clone()));
        self.packages.insert(file, Rc::clone(&package));
        Ok(package)
    }

    pub fn load(path: &Path, target: Option<&str>, action: Action) -> Result<(Self, usize)> {
        let mut graph = Self::default();
        let package = graph.package(path)?;
        let unit = package.select(target, action)?;
        let index = graph.plan(&package, unit.clone(), action)?;
        if action == Action::Run {
            for name in package
                .manifest
                .targets
                .keys()
                .filter(|name| *name != unit.name())
            {
                graph.plan(&package, Unit::Target(name.clone()), action)?;
            }
            for (name, module) in &package.modules {
                if (module.definition.api.is_some()
                    || module
                        .definition
                        .settings
                        .native
                        .bindings
                        .iter()
                        .any(|b| &b.name == name))
                    && !package.libraries.contains_key(name)
                {
                    graph.plan(&package, Unit::LocalModule(name.clone()), action)?;
                }
            }
        }
        Ok((graph, index))
    }

    // Only the root manifest can choose a compiler for the entire graph.
    pub fn bootstrap_seed(&self, root: usize) -> Option<&Path> {
        let package = &self.packages[&self.projects[root].manifest];
        package.manifest.bootstrap_seed.as_deref()
    }

    fn plan(&mut self, package: &Rc<Package>, unit: Unit, action: Action) -> Result<usize> {
        let publish = matches!(unit, Unit::Target(_));
        let index = self.visit(package, unit)?;
        if publish {
            self.targets.push(index);
        }
        self.sources.insert(index);
        let project = &self.projects[index];
        for (&dependency, &prebuilt) in &project.dependencies {
            if prebuilt {
                self.prebuilt.insert(dependency);
            } else if action == Action::Run || project.kind == Kind::Executable {
                self.sources.insert(dependency);
            }
        }
        Ok(index)
    }

    pub fn check_destinations(
        &self,
        target: &str,
        native_inputs: &BTreeSet<PathBuf>,
    ) -> Result<()> {
        for package in self.packages.values() {
            let mut filenames = BTreeMap::new();
            for (name, declaration) in &package.manifest.targets {
                let mut file = declaration.kind.artifact_name(name, target);
                if cfg!(windows) {
                    file = file.to_lowercase();
                }
                if let Some(other) = filenames.insert(file, name) {
                    return Err(format!(
                        "{}: targets '{other}' and '{name}' have the same output filename",
                        package.path.display()
                    )
                    .into());
                }
            }
            for (target_name, declaration) in &package.manifest.targets {
                let owner = if let Some(relative) = &declaration.entry {
                    let path = package.directory.join(relative);
                    package.source_owner(&dunce::canonicalize(&path).unwrap_or(path))
                } else {
                    declaration
                        .module
                        .as_ref()
                        .and_then(|name| package.modules.get(name))
                };
                for binding in declaration.settings.native.bindings.iter().chain(
                    owner
                        .into_iter()
                        .flat_map(|m| &m.definition.settings.native.bindings),
                ) {
                    let name = binding_name(target_name, &binding.name);
                    let key = if cfg!(windows) {
                        name.to_lowercase()
                    } else {
                        name.clone()
                    };
                    if let Some(other) = filenames.insert(key, target_name) {
                        return Err(format!(
                            "{}: generated file '{name}' conflicts with output of '{other}'",
                            binding.location
                        )
                        .into());
                    }
                }
            }
        }
        for &index in &self.targets {
            let project = &self.projects[index];
            let dir = project.output.join(target);
            for artifact in std::iter::once(project.artifact(target)).chain(
                project
                    .native
                    .bindings
                    .iter()
                    .map(|b| dir.join(project.binding_name(&b.name))),
            ) {
                if !artifact.try_exists()? {
                    continue;
                }
                let existing = canonical(&artifact)?;
                if self.inputs.contains(&existing) || native_inputs.contains(&existing) {
                    return Err(format!(
                        "output would overwrite a project input at {}",
                        artifact.display()
                    )
                    .into());
                }
            }
        }
        Ok(())
    }

    fn dependency(
        &mut self,
        package: &Rc<Package>,
        name: &str,
        location: &str,
    ) -> Result<(usize, bool)> {
        if let Some(external) = package.manifest.dependencies.get(name) {
            let provider = self.package(&package.directory.join(&external.path))?;
            let target = provider.libraries.get(name).ok_or_else(|| {
                format!(
                    "{}: dependency '{name}' must declare a library target with that module name",
                    provider.path.display()
                )
            })?;
            return Ok((
                self.visit(&provider, Unit::Target(target.clone()))?,
                external.prebuilt,
            ));
        }
        if let Some(target) = package.libraries.get(name) {
            return Ok((self.visit(package, Unit::Target(target.clone()))?, false));
        }
        if package.modules.contains_key(name) {
            return Ok((self.visit(package, Unit::LocalModule(name.into()))?, false));
        }
        Err(format!("{location}: unknown module '{name}' in uses").into())
    }

    fn visit(&mut self, package: &Rc<Package>, unit: Unit) -> Result<usize> {
        let key = (package.path.clone(), unit);
        if let Some(&index) = self.loaded.get(&key) {
            return Ok(index);
        }
        if !self.visiting.insert(key.clone()) {
            return Err(format!(
                "cyclic project dependency at {} ({})",
                package.path.display(),
                key.1.name()
            )
            .into());
        }
        let (mut project, uses) = package.resolve(&key.1)?;
        self.inputs.extend(project.entry.iter().cloned());
        for input in project
            .native
            .sources
            .iter()
            .chain(&project.native.archives)
        {
            if input.try_exists()? {
                self.inputs.insert(canonical(input)?);
            }
        }
        for (name, location) in uses {
            let (index, prebuilt) = self.dependency(package, &name, &location)?;
            for (&dependency, &prebuilt) in &self.projects[index].dependencies {
                project.add_dependency(dependency, prebuilt);
            }
            project.add_dependency(index, prebuilt);
        }
        // Executables may use independent providers of the same import name.
        // Each target's own dependency closure must still have one provider per name.
        let mut providers = BTreeMap::new();
        for library in project
            .dependencies
            .keys()
            .map(|&i| &self.projects[i])
            .chain(std::iter::once(&project))
            .filter(|p| p.kind == Kind::Library)
        {
            if let Some(previous) = providers.insert(&library.module, &library.manifest) {
                return Err(format!(
                    "module '{}' is supplied by {} and {}",
                    library.module,
                    previous.display(),
                    library.manifest.display()
                )
                .into());
            }
        }
        self.visiting.remove(&key);
        let index = self.projects.len();
        self.projects.push(project);
        self.loaded.insert(key, index);
        Ok(index)
    }
}
