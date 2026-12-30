// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/shuttle/Archives.rst

use crate::Result;
use crate::manifest::Kind;
use crate::project::Graph;
use object::Object;
use object::read::archive::ArchiveFile;
use std::collections::{BTreeMap, BTreeSet};
use std::fs;
use std::path::{Path, PathBuf};

fn check(bytes: &[u8], reference: &object::File, target: &str) -> Result<()> {
    let archive = ArchiveFile::parse(bytes).map_err(|e| format!("invalid static archive: {e}"))?;
    if archive.is_thin() {
        return Err(
            "thin archive refers to external files. Supply a regular static archive containing its members".into(),
        );
    }
    for member in archive.members() {
        let member = member?;
        let name = String::from_utf8_lossy(member.name());
        let object = object::File::parse(member.data(bytes)?)
            .map_err(|error| format!("member '{name}' is not a native object: {error}"))?;
        if object.kind() != object::ObjectKind::Relocatable
            || object.format() != reference.format()
            || object.architecture() != reference.architecture()
            || object.is_64() != reference.is_64()
            || object.is_little_endian() != reference.is_little_endian()
        {
            return Err(format!(
                "member '{name}' is a {:?} {:?} {:?} object, incompatible with {target}",
                object.format(),
                object.architecture(),
                object.kind()
            )
            .into());
        }
    }
    Ok(())
}

// A library build validates its own inputs. An executable also needs the archives
// of every provider in its link, including providers that were built elsewhere.
pub fn stage(
    graph: &Graph,
    target: &str,
    reference: &Path,
    directory: &Path,
) -> Result<Vec<Vec<PathBuf>>> {
    let mut owners = BTreeSet::new();
    for &index in &graph.targets {
        owners.insert(index);
        let project = &graph.projects[index];
        if project.kind == Kind::Executable {
            owners.extend(project.dependencies.keys().copied());
        }
    }
    let mut inputs = vec![Vec::new(); graph.projects.len()];
    if owners
        .iter()
        .all(|&i| graph.projects[i].native.archives.is_empty())
    {
        return Ok(inputs);
    }
    let bytes = fs::read(reference)?;
    let reference = object::File::parse(bytes.as_slice())?;
    let mut staged = BTreeMap::<PathBuf, PathBuf>::new();
    let mut stage_file = |path: &Path| -> Result<PathBuf> {
        let file = dunce::canonicalize(path)?;
        if let Some(name) = staged.get(&file) {
            return Ok(name.clone());
        }
        if !file.is_file() {
            return Err("expected a static archive file".into());
        }
        let bytes = fs::read(&file)?;
        check(&bytes, &reference, target)?;
        // The linker sees the exact bytes checked, even if a vendor rebuilds in place.
        let name = PathBuf::from(format!("native-{}.a", staged.len()));
        fs::write(directory.join(&name), bytes)?;
        staged.insert(file, name.clone());
        Ok(name)
    };
    for index in owners {
        let project = &graph.projects[index];
        for path in &project.native.archives {
            inputs[index].push(stage_file(path).map_err(|error| {
                format!(
                    "C archive '{}' for target '{}' in {} ({target}): {error}",
                    path.display(),
                    project.name,
                    project.manifest.display()
                )
            })?);
        }
    }
    Ok(inputs)
}
