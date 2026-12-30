// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/shuttle/Bindings.rst

use crate::Result;
use crate::manifest::{Bindings, Selection, c_identifier, identifier};
use clang::source::File;
use clang::{
	CallingConvention, Clang, Entity, EntityKind, EvaluationResult, Index, TranslationUnit, Type,
	TypeKind,
};
use std::collections::{BTreeMap, BTreeSet};
use std::fs;
use std::path::{Path, PathBuf};
use std::process::Command;

struct HeaderCompiler<'a> {
    index: &'a Index<'a>,
    driver: PathBuf,
    target: &'a str,
    dirs: &'a [PathBuf],
}

impl<'a> HeaderCompiler<'a> {
    // Use the same driver as the C adapter, including the SDK and defines chosen by a wrapper.
    fn command(&self) -> Command {
        let mut command = Command::new(&self.driver);
        command
            .arg(format!("--target={}", self.target))
            .args(["-x", "c", "-std=gnu11"]);
        if !self.target.contains("windows") {
            command.arg("-fPIC");
        }
        for dir in self.dirs {
            command.arg("-I").arg(dir);
        }
        command
    }

    fn parse(
        &self,
        path: &Path,
        source: &str,
        macros: bool,
    ) -> Result<std::result::Result<TranslationUnit<'a>, String>> {
        fs::write(path, source)?;
        let ast = path.with_extension("ast");
        let mut command = self.command();
        if macros {
            command.args(["-Xclang", "-detailed-preprocessing-record"]);
        }
        let output = command
            .arg("-emit-ast")
            .arg(path)
            .arg("-o")
            .arg(&ast)
            .output()
            .map_err(|e| format!("running {}: {e}", self.driver.display()))?;
        if !output.status.success() {
            return Ok(Err(String::from_utf8_lossy(&output.stderr).into_owned()));
        }
        let unit = TranslationUnit::from_ast(self.index, &ast).map_err(|()| format!("{} could not read the AST from {}. Set LIBCLANG_PATH to the library from the same Clang installation", clang::get_version(), self.driver.display()))?;
        Ok(Ok(unit))
    }

    // A detailed preprocessing record includes old definitions even after an #undef.
    fn active_macros(&self, path: &Path) -> Result<BTreeSet<String>> {
        let output = self.command().args(["-dM", "-E"]).arg(path).output()?;
        if !output.status.success() {
            return Err(String::from_utf8_lossy(&output.stderr).into_owned().into());
        }
        Ok(String::from_utf8_lossy(&output.stdout)
            .lines()
            .filter_map(|line| {
                line.strip_prefix("#define ")?
                    .split(['(', ' ', '\t'])
                    .next()
            })
            .map(str::to_owned)
            .collect())
    }
}

// Ask the target about its actual stdint types. On LP64, for example, long
// and long long have the same width but are distinct C function parameter types.
const INTEGERS: &[(&str, &str)] = &[
    ("INT8", "int<8>"),
    ("UINT8", "unsigned int<8>"),
    ("INT16", "int<16>"),
    ("UINT16", "unsigned int<16>"),
    ("INT32", "int<32>"),
    ("UINT32", "unsigned int<32>"),
    ("INT64", "int<64>"),
    ("UINT64", "unsigned int<64>"),
];

struct Scalars {
    integers: Vec<(TypeKind, &'static str)>,
    size: TypeKind,
}

impl Scalars {
    fn spelling(&self, ty: Type) -> Result<&'static str> {
        let kind = ty.get_canonical_type().get_kind();
        if kind == self.size {
            let mut alias = Some(ty);
            while let Some(t) = alias {
                let Some(decl) = t.get_declaration() else {
                    break;
                };
                if decl.get_name().as_deref() == Some("size_t") {
                    return Ok("usize");
                }
                alias = decl.get_typedef_underlying_type();
            }
        }
        match kind {
            TypeKind::Void => Ok("void"),
            TypeKind::Bool => Ok("bool"),
            TypeKind::Float => Ok("float<32>"),
            TypeKind::Double => Ok("float<64>"),
            _ => self
                .integers
                .iter()
                .find(|(k, _)| *k == kind)
                .map(|(_, name)| *name)
                .ok_or_else(|| format!("unsupported C type '{}'", ty.get_display_name()).into()),
        }
    }
}

fn read_only_bytes(adjusted: Type, scalars: &Scalars) -> bool {
    // Clang adjusts C array parameters to pointers in the function prototype.
    adjusted.get_pointee_type().is_some_and(|t| {
        t.get_address_space() == 0
            && t.is_const_qualified()
            && !t.is_volatile_qualified()
            && matches!(scalars.spelling(t), Ok("unsigned int<8>"))
    })
}

fn function(
    entity: Entity,
    c_name: &str,
    name: &str,
    scalars: &Scalars,
    selection: Option<&Selection>,
) -> Result<String> {
    let ty = entity.get_type().ok_or("missing C function type")?;
    if ty.get_kind() != TypeKind::FunctionPrototype || ty.is_variadic() {
        return Err("requires a fixed C prototype".into());
    }
    if ty.get_calling_convention() != Some(CallingConvention::Cdecl) {
        return Err("unsupported C calling convention".into());
    }
    let result = scalars.spelling(ty.get_result_type().ok_or("missing C result type")?)?;
    let args = entity.get_arguments().ok_or("missing C parameters")?;
    let adjusted = ty
        .get_canonical_type()
        .get_argument_types()
        .ok_or("missing C prototype parameters")?;
    let mut names: BTreeSet<_> = args.iter().filter_map(|a| a.get_name()).collect();
    let mut params = Vec::new();
    if let Some(selection) = selection {
        for pointer in selection.borrows.keys() {
            if !names.contains(pointer) {
                return Err(format!("unknown buffer parameter '{pointer}'").into());
            }
        }
    }
    let mut arguments = args.iter().enumerate();
    while let Some((i, arg)) = arguments.next() {
        let param = match arg.get_name().filter(|n| identifier(n).is_ok()) {
            Some(n) => n,
            None => {
                let mut n = format!("arg{i}");
                while !names.insert(n.clone()) {
                    n.push('_');
                }
                n
            }
        };
        let ty = arg.get_type().ok_or("missing C parameter type")?;
        let bytes = read_only_bytes(adjusted[i], scalars);
        let count = selection.and_then(|s| s.borrows.get(&arg.get_name()?));
        if let Some(count) = count {
            if !bytes {
                return Err(format!(
                    "borrow '{param}' requires a pointer to const, nonvolatile unsigned bytes"
                )
                .into());
            }
            let next = arguments.next().map(|(_, argument)| argument);
            if !next.is_some_and(|p| {
                p.get_name().as_ref() == Some(count)
                    && p.get_type()
                        .is_some_and(|t| t.get_canonical_type().get_kind() == scalars.size)
            }) {
                return Err(format!(
                    "borrow '{param}' requires the immediately following size_t parameter '{count}'"
                )
                .into());
            }
            params.push(format!("final unsigned int<8>[] {param}"));
        } else if bytes {
            return Err(format!("read-only byte pointer '{param}' requires a borrow declaration naming its count and promising call-scoped use").into());
        } else {
            params.push(format!("{} {param}", scalars.spelling(ty)?));
        }
    }
    Ok(format!(
        "pub fn<{result}> {name}({}) = interop<C>(\"{c_name}\");",
        params.join(", ")
    ))
}

fn constant(entity: Entity, c_name: &str, name: &str, scalars: &Scalars) -> Result<String> {
    let expr = entity
        .get_children()
        .into_iter()
        .last()
        .ok_or("expected a scalar constant expression")?;
    let ty = scalars.spelling(expr.get_type().ok_or("missing constant type")?)?;
    let value = match entity.evaluate() {
        Some(EvaluationResult::SignedInteger(n)) if ty == "bool" => (n != 0).to_string(),
        Some(EvaluationResult::UnsignedInteger(n)) if ty == "bool" => (n != 0).to_string(),
        Some(EvaluationResult::SignedInteger(n)) => n.to_string(),
        Some(EvaluationResult::UnsignedInteger(n)) => n.to_string(),
        Some(EvaluationResult::Float(n)) if n.is_finite() => {
            format!("interop<C> {{ return {n:e}; }}")
        }
        Some(EvaluationResult::Float(_)) => format!("interop<C> {{ return ({c_name}); }}"),
        _ => return Err("expected a scalar constant expression".into()),
    };
    Ok(format!("pub fn<{ty}> {name}() = {value};"))
}

// Most headers need just one additional parse for all constants. Isolate an
// ill-formed expansion (such as a type or a statement) without losing its neighbors.
fn probe_constants(
    compiler: &HeaderCompiler,
    path: &Path,
    include: &str,
    names: &[(&str, &str)],
    scalars: &Scalars,
    lines: &mut BTreeMap<String, Result<String>>,
) -> Result<()> {
    if names.is_empty() {
        return Ok(());
    }
    let mut source = include.to_owned();
    for (i, (name, _)) in names.iter().enumerate() {
        source.push_str(&format!(
            "static const __typeof__(({name})) __cloth_bind_value_{i} = ({name});\n"
        ));
    }
    match compiler.parse(path, &source, false)? {
        Ok(probe) => {
            for value in probe.get_entity().get_children() {
                if !value.is_in_main_file() {
                    continue;
                }
                let Some(i) = value
                    .get_name()
                    .and_then(|n| n.strip_prefix("__cloth_bind_value_")?.parse::<usize>().ok())
                else {
                    continue;
                };
                if let Some(&(c_name, name)) = names.get(i) {
                    lines.insert(c_name.into(), constant(value, c_name, name, scalars));
                }
            }
        }
        Err(_) if names.len() == 1 => {
            lines.insert(
                names[0].0.into(),
                Err("expected a C scalar constant expression".into()),
            );
        }
        Err(_) => {
            let (left, right) = names.split_at(names.len() / 2);
            probe_constants(compiler, path, include, left, scalars, lines)?;
            probe_constants(compiler, path, include, right, scalars, lines)?;
        }
    }
    Ok(())
}

fn declarations<'tu>(
    binding: &Bindings,
    children: &[Entity<'tu>],
    header: File<'tu>,
    scalars: &Scalars,
    compiler: &HeaderCompiler,
    input: &Path,
) -> Result<BTreeMap<String, Entity<'tu>>> {
    let auto = binding.selected.is_empty();
    let mut items = BTreeMap::new();
    let mut macros = BTreeMap::new();
    let members = children
        .iter()
        .filter(|e| e.get_kind() == EntityKind::EnumDecl)
        .flat_map(Entity::get_children);
    for e in children.iter().copied().chain(members) {
        let kind = e.get_kind();
        if !e.is_declaration() && kind != EntityKind::MacroDefinition {
            continue;
        }
        let Some(loc) = e.get_location() else {
            continue;
        };
        let Some(file) = loc.get_expansion_location().file else {
            continue;
        };
        if e.is_in_main_file() {
            continue;
        }
        let Some(name) = e.get_name() else { continue };
        if (!auto && !binding.selected.contains_key(&name)) || (auto && name.starts_with("__")) {
            continue;
        }
        if kind == EntityKind::MacroDefinition {
            macros.insert(name, (e, file == header));
            continue;
        }
        if auto && file != header {
            continue;
        }
        // Scalar typedefs contribute to signatures. Tags and typedefs share
        // spellings with functions in C and must not hide a callable symbol.
        if matches!(
            e.get_kind(),
            EntityKind::TypedefDecl
                | EntityKind::EnumDecl
                | EntityKind::StructDecl
                | EntityKind::UnionDecl
        ) {
            if auto
                && (e.get_kind() == EntityKind::EnumDecl
                    || e.get_typedef_underlying_type()
                        .is_some_and(|t| scalars.spelling(t).is_ok()))
            {
                continue;
            }
            items.entry(name).or_insert(e);
            continue;
        }
        items.insert(name, e);
    }
    if macros
        .iter()
        .any(|(n, (_, direct))| !auto || *direct || items.contains_key(n))
    {
        let active = compiler.active_macros(input)?;
        for (name, (definition, direct)) in macros {
            if !active.contains(&name) {
                continue;
            }
            if auto
                && (!direct
                    || definition
                        .get_range()
                        .is_some_and(|r| r.tokenize().len() <= 1))
            {
                items.remove(&name);
            } else {
                items.insert(name, definition);
            }
        }
    }
    for name in binding.selected.keys() {
        if !items.contains_key(name) {
            return Err(format!(
                "'{}': no declaration of '{name}' in the header or its includes",
                binding.header
            )
            .into());
        }
    }
    Ok(items)
}

pub fn generate(
    binding: &Bindings,
    dirs: &[PathBuf],
    target: &str,
    output: &Path,
) -> Result<BTreeSet<PathBuf>> {
    let driver = std::env::var_os("CLOTH_CLANG")
        .filter(|s| !s.is_empty())
        .unwrap_or_else(|| "clang".into());
    let clang = Clang::new().map_err(|e| format!("loading libclang: {e}. Set LIBCLANG_PATH to the library from the selected Clang installation"))?;
    let index = Index::new(&clang, false, false);
    let compiler = HeaderCompiler {
        index: &index,
        target,
        dirs,
        driver: driver.into(),
    };
    let input = output.with_extension("c");
    let include = format!("#include <{}>\n", binding.header);
    let mut source = String::new();
    for (c, _) in INTEGERS {
        source.push_str(&format!("typedef __{c}_TYPE__ __cloth_bind_{c};\n"));
    }
    source.push_str("typedef __SIZE_TYPE__ __cloth_bind_size;\n");
    source.push_str(&include);
    let unit = compiler.parse(&input, &source, true)??;
    let children = unit.get_entity().get_children();
    let header = children
        .iter()
        .find(|e| e.get_kind() == EntityKind::InclusionDirective && e.is_in_main_file())
        .and_then(|e| e.get_file())
        .ok_or("Clang did not resolve the requested header")?;
    let builtin = |name: &str| -> Result<TypeKind> {
        let alias = format!("__cloth_bind_{name}");
        children
            .iter()
            .find(|e| e.is_in_main_file() && e.get_name().as_deref() == Some(&alias))
            .and_then(|e| e.get_typedef_underlying_type())
            .map(|t| t.get_canonical_type().get_kind())
            .ok_or_else(|| format!("Clang did not provide target type {name}").into())
    };
    let scalars = Scalars {
        integers: INTEGERS
            .iter()
            .map(|(c, cloth)| Ok((builtin(c)?, *cloth)))
            .collect::<Result<_>>()?,
        size: builtin("size")?,
    };
    let items = declarations(binding, &children, header, &scalars, &compiler, &input)?;
    let constants: Vec<_> = items
        .iter()
        .filter(|(_, e)| {
            e.get_kind() == EntityKind::EnumConstantDecl
                || (e.get_kind() == EntityKind::MacroDefinition && !e.is_function_like_macro())
        })
        .map(|(n, _)| {
            (
                n.as_str(),
                binding.selected.get(n).map_or(n, |s| &s.name).as_str(),
            )
        })
        .collect();
    let mut lines = BTreeMap::new();
    probe_constants(
        &compiler,
        &output.with_extension("constants.c"),
        &include,
        &constants,
        &scalars,
        &mut lines,
    )?;
    let mut result = format!("interop<C> {{\n    {}}}\n", include);
    for (c_name, entity) in items {
        let selection = binding.selected.get(&c_name);
        let name = selection.map_or(&c_name, |s| &s.name);
        let mut translate = || -> Result<String> {
            if entity.get_kind() != EntityKind::FunctionDecl
                && selection.is_some_and(|s| !s.borrows.is_empty())
            {
                return Err("borrow requires a C function".into());
            }
            if !c_identifier(&c_name) {
                return Err("unsupported C identifier".into());
            }
            if identifier(name).is_err() {
                return Err(format!(
                    "'{name}' is not a Cloth identifier. Give the selection an 'as' name"
                )
                .into());
            }
            match entity.get_kind() {
                EntityKind::FunctionDecl => function(entity, &c_name, name, &scalars, selection),
                EntityKind::MacroDefinition if entity.is_function_like_macro() => {
                    Err("function-like macro".into())
                }
                EntityKind::MacroDefinition | EntityKind::EnumConstantDecl => lines
                    .remove(&c_name)
                    .unwrap_or_else(|| Err("expected an object-like scalar constant".into())),
                _ => Err("expected a function or an object-like scalar constant".into()),
            }
        };
        match translate() {
            Ok(line) => {
                result.push('\n');
                result.push_str(&line);
                result.push('\n');
            }
            Err(error) => {
                let (file, line, column) = entity.get_location().unwrap().get_presumed_location();
                let reason = format!(
                    "{file}:{line}:{column}: cannot generate '{c_name}': {error}. Use a handwritten C body to wrap this declaration."
                );
                if !binding.selected.is_empty() {
                    return Err(reason.into());
                }
                eprintln!("shuttle: {reason}");
            }
        }
    }
    fs::write(output, result)?;
    children
        .iter()
        .filter(|e| e.get_kind() == EntityKind::InclusionDirective)
        .filter_map(Entity::get_file)
        .map(|f| Ok(dunce::canonicalize(f.get_path())?))
        .collect()
}
