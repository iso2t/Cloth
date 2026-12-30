// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/shuttle/Manifest.rst
// See Documentation/shuttle/C.rst

use crate::Result;
use kdl::{KdlDocument, KdlEntry, KdlNode};
use std::collections::{BTreeMap, BTreeSet};
use std::error::Error;
use std::fmt::Display;
use std::fs;
use std::path::{Component, Path, PathBuf};
use unicode_normalization::UnicodeNormalization;

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub enum Kind {
    Executable,
    Library,
}

// Module import name and the manifest location of its uses declaration.
pub type Uses = BTreeMap<String, String>;

#[derive(Clone)]
pub struct Selection {
    pub name: String,
    pub borrows: BTreeMap<String, String>,
}

#[derive(Clone)]
pub struct Bindings {
    pub name: String,
    pub header: String,
    pub location: String,
    pub selected: BTreeMap<String, Selection>,
}

#[derive(Clone, Default)]
pub struct NativeC {
    pub include_dirs: Vec<PathBuf>,
    pub sources: Vec<PathBuf>,
    pub archives: Vec<PathBuf>,
    pub bindings: Vec<Bindings>,
}

#[derive(Clone, Default)]
pub struct Settings {
    pub uses: Uses,
    pub native: NativeC,
}

impl Settings {
    pub fn include(&mut self, module: &Settings) {
        self.uses.extend(module.uses.clone());
        for (dest, paths) in [
            (&mut self.native.include_dirs, &module.native.include_dirs),
            (&mut self.native.sources, &module.native.sources),
        ] {
            for path in paths {
                if !dest.contains(path) {
                    dest.push(path.clone());
                }
            }
        }
        self.native
            .archives
            .extend_from_slice(&module.native.archives);
        self.native
            .bindings
            .extend_from_slice(&module.native.bindings);
    }
}

#[derive(Clone)]
pub struct Target {
    pub kind: Kind,
    pub entry: Option<PathBuf>,
    pub module: Option<String>,
    pub settings: Settings,
}

pub struct Dependency {
    pub path: PathBuf,
    pub prebuilt: bool,
}

pub struct Manifest {
    pub name: String,
    pub bootstrap_seed: Option<PathBuf>,
    pub default_target: Option<String>,
    pub targets: BTreeMap<String, Target>,
    pub includes: BTreeSet<PathBuf>,
    pub dependencies: BTreeMap<String, Dependency>,
    pub output: PathBuf,
}

pub struct Module {
    pub name: String,
    pub location: String,
    pub api: Option<PathBuf>,
    pub settings: Settings,
}

struct Source<'a> {
    path: &'a Path,
    text: &'a str,
    line_starts: Vec<usize>,
}

impl Source<'_> {
    fn location(&self, offset: usize) -> String {
        let line = self.line_starts.partition_point(|&start| start <= offset);
        let column = self.text[self.line_starts[line - 1]..offset]
            .chars()
            .count()
            + 1;
        format!("{}:{line}:{column}", self.path.display())
    }

    fn error(&self, offset: usize, message: impl Display) -> Box<dyn Error> {
        format!("{}: {message}", self.location(offset)).into()
    }

    // Every manifest node has one string argument and a fixed set of properties.
    fn argument<'a>(
        &self,
        node: &'a KdlNode,
        properties: &[&str],
        children: bool,
    ) -> Result<&'a str> {
        let mut argument = None;
        let mut seen = BTreeSet::new();
        for entry in node.entries() {
            if let Some(key) = entry.name() {
                let key = key.value();
                if !properties.contains(&key) {
                    return Err(self.error(
                        entry.span().offset(),
                        format!("unknown property '{key}' on '{}'", node.name().value()),
                    ));
                }
                if !seen.insert(key) {
                    return Err(
                        self.error(entry.span().offset(), format!("duplicate property '{key}'"))
                    );
                }
            } else if argument.is_some() {
                return Err(self.error(entry.span().offset(), "expected one argument"));
            } else {
                argument = Some(self.string(entry)?);
            }
        }
        if !children && node.children().is_some() {
            return Err(self.error(
                node.span().offset(),
                format!("'{}' cannot contain child nodes", node.name().value()),
            ));
        }
        argument.ok_or_else(|| {
            self.error(
                node.span().offset(),
                format!("'{}' requires a string argument", node.name().value()),
            )
        })
    }

    fn string<'a>(&self, entry: &'a KdlEntry) -> Result<&'a str> {
        entry
            .value()
            .as_string()
            .filter(|s| !s.is_empty())
            .ok_or_else(|| self.error(entry.span().offset(), "expected a nonempty string"))
    }

    fn property<'a>(&self, node: &'a KdlNode, key: &str) -> Result<Option<&'a str>> {
        node.entry(key).map(|entry| self.string(entry)).transpose()
    }

    fn native_c(&self, node: &KdlNode) -> Result<NativeC> {
        let language = self.argument(node, &[], true)?;
        if language != "c" {
            return Err(self.error(
                node.span().offset(),
                format!("unknown native language '{language}'"),
            ));
        }
        let mut native = NativeC::default();
        for child in node.iter_children() {
            let kind = child.name().value();
            if kind == "bindings" {
                native.bindings.push(self.bindings(child)?);
                continue;
            }
            let paths = match kind {
                "include-dir" => &mut native.include_dirs,
                "source" => &mut native.sources,
                "archive" => &mut native.archives,
                other => {
                    return Err(self.error(
                        child.span().offset(),
                        format!("unknown native C node '{other}'"),
                    ));
                }
            };
            let value = self.argument(child, &[], false)?;
            let path = self.path.parent().unwrap().join(value);
            if kind != "archive" && paths.contains(&path) {
                return Err(self.error(
                    child.span().offset(),
                    format!("duplicate native C path '{value}'"),
                ));
            }
            paths.push(path);
        }
        Ok(native)
    }

    fn bindings(&self, node: &KdlNode) -> Result<Bindings> {
        let offset = node.span().offset();
        let name = self.identifier(node, self.argument(node, &["header"], true)?)?;
        let header = self
            .property(node, "header")?
            .ok_or_else(|| self.error(offset, "bindings requires a header"))?;
        if header.contains(['<', '>', '"', '\\', ':'])
            || header.chars().any(char::is_control)
            || Path::new(header).is_absolute()
        {
            return Err(self.error(
                offset,
                "header must be a relative C include name using forward slashes",
            ));
        }
        let mut selected = BTreeMap::new();
        let mut aliases = BTreeSet::new();
        for child in node.iter_children() {
            if child.name().value() != "select" {
                return Err(self.error(child.span().offset(), "expected select in bindings"));
            }
            let symbol = self.argument(child, &["as"], true)?;
            if !c_identifier(symbol) {
                return Err(self.error(
                    child.span().offset(),
                    format!("invalid C identifier '{symbol}'"),
                ));
            }
            let alias = match self.property(child, "as")? {
                Some(alias) => self.identifier(child, alias)?,
                None => symbol.to_owned(),
            };
            let mut borrows = BTreeMap::new();
            let mut parameters = BTreeSet::new();
            for pair in child.iter_children() {
                let offset = pair.span().offset();
                if pair.name().value() != "borrow" {
                    return Err(self.error(offset, "expected borrow in select"));
                }
                let pointer = self.argument(pair, &["count"], false)?;
                let count = self
                    .property(pair, "count")?
                    .ok_or_else(|| self.error(offset, "borrow requires a count parameter"))?;
                for param in [pointer, count] {
                    if !c_identifier(param) || !parameters.insert(param) {
                        return Err(self.error(
                            offset,
                            format!("invalid or repeated C borrow parameter '{param}'"),
                        ));
                    }
                }
                borrows.insert(pointer.to_owned(), count.to_owned());
            }
            if selected
                .insert(
                    symbol.into(),
                    Selection {
                        name: alias.clone(),
                        borrows,
                    },
                )
                .is_some()
                || !aliases.insert(alias.clone())
            {
                return Err(self.error(
                    child.span().offset(),
                    format!("duplicate binding selection or name '{alias}'"),
                ));
            }
        }
        Ok(Bindings {
            name,
            header: header.into(),
            selected,
            location: self.location(offset),
        })
    }

    fn settings(&self, node: &KdlNode) -> Result<Settings> {
        let mut uses = Uses::new();
        let mut native = None;
        for child in node.iter_children() {
            if child.name().value() == "native" {
                if native.is_some() {
                    return Err(self.error(child.span().offset(), "duplicate native configuration"));
                }
                native = Some(self.native_c(child)?);
                continue;
            }
            if child.name().value() != "uses" {
                return Err(self.error(
                    child.span().offset(),
                    format!(
                        "unknown node '{}' in '{}'",
                        child.name().value(),
                        node.name().value()
                    ),
                ));
            }
            let name = self.argument(child, &[], false)?;
            if uses
                .insert(
                    self.identifier(child, name)?,
                    self.location(child.span().offset()),
                )
                .is_some()
            {
                return Err(self.error(child.span().offset(), format!("duplicate use of '{name}'")));
            }
        }
        Ok(Settings {
            uses,
            native: native.unwrap_or_default(),
        })
    }

    fn identifier(&self, node: &KdlNode, name: &str) -> Result<String> {
        identifier(name).map_err(|error| self.error(node.span().offset(), error))
    }
}

// Compiler/Frontend/src/token/token.co defines the reserved keywords. The lexer also
// treats a lone underscore as a discard token.
const RESERVED: &[&str] = &[
    "_",
    "bool",
    "break",
    "char",
    "class",
    "const",
    "continue",
    "def",
    "default",
    "delete",
    "do",
    "else",
    "enum",
    "false",
    "final",
    "float",
    "fn",
    "for",
    "if",
    "init",
    "int",
    "interface",
    "interop",
    "is",
    "isize",
    "mod",
    "mt",
    "new",
    "null",
    "operator",
    "override",
    "pub",
    "return",
    "self",
    "state",
    "string",
    "struct",
    "true",
    "typedef",
    "typeinfo",
    "unsigned",
    "using",
    "usize",
    "virtual",
    "void",
    "while",
];

pub fn c_identifier(name: &str) -> bool {
    let mut bytes = name.bytes();
    bytes
        .next()
        .is_some_and(|b| b == b'_' || b.is_ascii_alphabetic())
        && bytes.all(|b| b == b'_' || b.is_ascii_alphanumeric())
}

pub fn identifier(name: &str) -> Result<String> {
    let mut chars = name.chars();
    let valid = chars
        .next()
        .is_some_and(|c| c == '_' || unicode_ident::is_xid_start(c))
        && chars.all(unicode_ident::is_xid_continue);
    valid
        .then(|| name.nfc().collect::<String>())
        .filter(|key| !RESERVED.contains(&key.as_str()))
        .ok_or_else(|| format!("module name '{name}' must be a Cloth identifier").into())
}

fn read<T>(
    path: &Path,
    root: &str,
    decode: impl FnOnce(&Source, &KdlNode) -> Result<T>,
) -> Result<T> {
    let text = fs::read_to_string(path).map_err(|error| format!("{}: {error}", path.display()))?;
    let mut line_starts = vec![0];
    for (index, character) in text.char_indices() {
        match character {
            '\r' if text.as_bytes().get(index + 1) == Some(&b'\n') => {}
            '\r' | '\n' | '\u{0085}' | '\u{000b}' | '\u{000c}' | '\u{2028}' | '\u{2029}' => {
                line_starts.push(index + character.len_utf8());
            }
            _ => {}
        }
    }
    let source = Source {
        path,
        text: &text,
        line_starts,
    };
    let doc = KdlDocument::parse_v2(&text).map_err(|error| {
        if let Some(first) = error.diagnostics.first() {
            source.error(
                first.span.offset(),
                first.message.as_deref().unwrap_or("invalid KDL"),
            )
        } else {
            source.error(0, error)
        }
    })?;
    let node = match doc.nodes() {
        [node] if node.name().value() == root => node,
        nodes => {
            let offset = nodes
                .iter()
                .find(|n| n.name().value() != root)
                .or(nodes.get(1))
                .map_or(0, |n| n.span().offset());
            return Err(source.error(offset, format!("expected one '{root}' node")));
        }
    };
    decode(&source, node)
}

pub fn filename(name: &str) -> bool {
    Path::new(name).file_name().is_some_and(|part| part == name)
        && !name.contains(['/', '\\', ':', '\0'])
}

impl Module {
    pub fn read(path: &Path) -> Result<Self> {
        read(path, "module", |source, node| {
            let name = source.argument(node, &["api"], true)?;
            Ok(Self {
                name: source.identifier(node, name)?,
                location: source.location(node.span().offset()),
                api: source.property(node, "api")?.map(PathBuf::from),
                settings: source.settings(node)?,
            })
        })
    }
}

impl Manifest {
    pub fn read(path: &Path) -> Result<Self> {
        read(path, "project", |source, node| {
            let name = source.argument(node, &["version"], true)?;
            if !filename(name) {
                return Err(source.error(
                    node.span().offset(),
                    format!("invalid project name '{name}'"),
                ));
            }
            source.property(node, "version")?;
            let mut manifest = Self {
                name: name.to_owned(),
                bootstrap_seed: None,
                default_target: None,
                targets: BTreeMap::new(),
                includes: BTreeSet::new(),
                dependencies: BTreeMap::new(),
                output: PathBuf::new(),
            };
            for child in node.iter_children() {
                let offset = child.span().offset();
                match child.name().value() {
                    "bootstrap-seed" => {
                        let seed = Path::new(source.argument(child, &[], false)?);
                        let relative = seed
                            .components()
                            .all(|part| matches!(part, Component::Normal(_) | Component::CurDir));
                        if !relative || seed.file_name().is_none() {
                            return Err(source
                                .error(offset, "bootstrap-seed requires a project-relative file"));
                        }
                        if manifest.bootstrap_seed.replace(seed.to_owned()).is_some() {
                            return Err(source.error(offset, "duplicate bootstrap-seed"));
                        }
                    }
                    "include" => {
                        let dir = source.argument(child, &[], false)?;
                        if !filename(dir) {
                            return Err(
                                source.error(offset, "include requires a direct child directory")
                            );
                        }
                        if !manifest.includes.insert(dir.into()) {
                            return Err(source.error(offset, format!("duplicate include '{dir}'")));
                        }
                    }
                    "output" => {
                        let dir = source.argument(child, &[], false)?;
                        if !manifest.output.as_os_str().is_empty() {
                            return Err(source.error(offset, "duplicate output directory"));
                        }
                        manifest.output = dir.into();
                    }
                    "target" => manifest.add_target(source, child)?,
                    "dependency" => {
                        let name = source.argument(child, &["path", "prebuilt"], false)?;
                        let path = source
                            .property(child, "path")?
                            .ok_or_else(|| source.error(offset, "dependency requires a path"))?;
                        let prebuilt = child
                            .entry("prebuilt")
                            .map(|entry| {
                                entry.value().as_bool().ok_or_else(|| {
                                    source.error(
                                        entry.span().offset(),
                                        "prebuilt requires #true or #false",
                                    )
                                })
                            })
                            .transpose()?
                            .unwrap_or(false);
                        if manifest
                            .dependencies
                            .insert(
                                source.identifier(child, name)?,
                                Dependency {
                                    path: path.into(),
                                    prebuilt,
                                },
                            )
                            .is_some()
                        {
                            return Err(
                                source.error(offset, format!("duplicate dependency '{name}'"))
                            );
                        }
                    }
                    other => {
                        return Err(source.error(offset, format!("unknown project node '{other}'")));
                    }
                }
            }
            if manifest.targets.is_empty() {
                return Err(
                    source.error(node.span().offset(), "project requires at least one target")
                );
            }
            if manifest.output.as_os_str().is_empty() {
                manifest.output = "build".into();
            }
            Ok(manifest)
        })
    }

    fn add_target(&mut self, source: &Source, node: &KdlNode) -> Result<()> {
        let offset = node.span().offset();
        let kind = match source.argument(node, &["name", "entry", "module"], true)? {
            "executable" => Kind::Executable,
            "library" => Kind::Library,
            other => return Err(source.error(offset, format!("unknown target kind '{other}'"))),
        };
        let name = source.property(node, "name")?;
        let target_name = name.unwrap_or(&self.name).to_owned();
        if !filename(&target_name) {
            return Err(source.error(offset, format!("invalid target name '{target_name}'")));
        }
        let entry = source.property(node, "entry")?.map(PathBuf::from);
        let module = source.property(node, "module")?;
        if kind == Kind::Executable && (entry.is_none() || module.is_some()) {
            return Err(source.error(
                offset,
                "executable target requires an entry and accepts no module property",
            ));
        }
        if entry.is_none() && module.is_none() {
            return Err(source.error(offset, "library target requires an entry or module"));
        }
        let module = (kind == Kind::Library)
            .then(|| source.identifier(node, module.unwrap_or(&self.name)))
            .transpose()?;
        if name.is_none() {
            self.default_target = Some(target_name.clone());
        }
        let target = Target {
            kind,
            entry,
            module,
            settings: source.settings(node)?,
        };
        if self.targets.insert(target_name.clone(), target).is_some() {
            return Err(source.error(offset, format!("duplicate target name '{target_name}'")));
        }
        Ok(())
    }
}
