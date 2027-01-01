// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/shuttle/Build.rst

use crate::Result;
use std::fs;
use std::io::{self, ErrorKind};
use std::path::{Path, PathBuf};
use std::process;

const PUBLISHING: &str = "publishing-v1";

pub(crate) struct Staging {
    pub(crate) path: PathBuf,
    keep: bool,
}

// Keep the file between operations so waiters and new arrivals lock the same
// file. Closing the handle, including on process exit, releases the lock.
pub(crate) fn lock_directory(directory: &Path) -> Result<fs::File> {
    let path = directory.join(".shuttle.lock");
    let file = fs::File::options()
        .read(true)
        .write(true)
        .create(true)
        .truncate(false)
        .open(&path)
        .map_err(|e| format!("opening {}: {e}", path.display()))?;
    fs2::FileExt::lock_exclusive(&file).map_err(|e| format!("locking {}: {e}", path.display()))?;
    Ok(file)
}

struct Replacement<'a> {
    staged: &'a Path,
    artifact: &'a Path,
    undo: Option<Undo>,
}

enum Undo {
    Restore(PathBuf),
    Withdraw(PathBuf),
}

fn artifact_type(path: &Path) -> io::Result<Option<fs::FileType>> {
    match fs::symlink_metadata(path) {
        Ok(entry) if entry.is_file() || entry.is_symlink() => Ok(Some(entry.file_type())),
        Ok(_) => Err(io::Error::new(ErrorKind::InvalidInput, "expected a file")),
        Err(e) if e.kind() == ErrorKind::NotFound => Ok(None),
        Err(e) => Err(e),
    }
}

impl Undo {
    fn apply(&self, artifact: &Path) -> io::Result<()> {
        let current = artifact_type(artifact)?;
        match self {
            Self::Restore(backup) => fs::rename(backup, artifact),
            // On Windows deleting an open file can leave its name inaccessible
            // until the last reader closes it. Move it over its own empty record
            // so the output name is free and a second recovery is harmless.
            Self::Withdraw(record) if current.is_some() => fs::rename(artifact, record),
            Self::Withdraw(_) => Ok(()),
        }
    }
}

// Only a publisher holding the output lock creates this marker. A marker
// still present when the lock is reacquired belongs to an unfinished publish.
fn unfinished(directory: &Path) -> Result<Vec<PathBuf>> {
    let mut pending = Vec::new();
    let entries = match fs::read_dir(directory) {
        Ok(entries) => entries,
        Err(e) if e.kind() == ErrorKind::NotFound => return Ok(pending),
        Err(e) => return Err(e.into()),
    };
    for entry in entries {
        let entry = entry?;
        let name = entry.file_name();
        let scratch = name
            .to_str()
            .and_then(|s| s.strip_prefix(".shuttle-"))
            .and_then(|s| s.split_once('-'))
            .is_some_and(|(pid, attempt)| {
                pid.parse::<u32>().is_ok() && attempt.parse::<u32>().is_ok()
            });
        if !scratch {
            continue;
        }
        let kind = match entry.file_type() {
            Ok(kind) => kind,
            Err(e) if e.kind() == ErrorKind::NotFound => continue,
            Err(e) => return Err(e.into()),
        };
        if kind.is_dir() {
            match fs::symlink_metadata(entry.path().join(PUBLISHING)) {
                Ok(marker) if marker.is_file() => pending.push(entry.path()),
                Ok(_) => {}
                Err(e) if e.kind() == ErrorKind::NotFound => {}
                Err(e) => return Err(e.into()),
            }
        }
    }
    Ok(pending)
}

fn recover(directory: &Path) -> Result<()> {
    for scratch in unfinished(directory)? {
        for (subdir, existed) in [("previous", true), ("created", false)] {
            let records = scratch.join(subdir);
            if !fs::symlink_metadata(&records)?.is_dir() {
                return Err(format!("invalid publication records at {}", records.display()).into());
            }
            let entries = fs::read_dir(records)?.collect::<io::Result<Vec<_>>>()?;
            for entry in entries {
                let artifact = directory.join(entry.file_name());
                let undo = if existed {
                    Undo::Restore(entry.path())
                } else {
                    Undo::Withdraw(entry.path())
                };
                undo.apply(&artifact).map_err(|e| {
                    format!(
                        "recovering {} from {}: {e}",
                        artifact.display(),
                        scratch.display()
                    )
                })?;
            }
        }
        fs::remove_file(scratch.join(PUBLISHING))?;
        fs::remove_dir_all(scratch)?;
    }
    Ok(())
}

// Distributed prebuilt directories can be read-only and can omit the lock.
pub(crate) fn read_published(directory: &Path) -> Result<Option<fs::File>> {
    let lock = directory.parent().unwrap().join(".shuttle.lock");
    let file = match fs::File::open(&lock) {
        Ok(file) => file,
        Err(e) if e.kind() == ErrorKind::NotFound => return Ok(None),
        Err(e) => return Err(format!("opening {}: {e}", lock.display()).into()),
    };
    fs2::FileExt::lock_shared(&file)?;
    if !unfinished(directory)?.is_empty() {
        fs2::FileExt::unlock(&file)?;
        fs2::FileExt::lock_exclusive(&file)?;
        recover(directory)?;
    }
    Ok(Some(file))
}

impl<'a> Replacement<'a> {
    fn prepare(staged: &'a Path, artifact: &'a Path) -> Result<Self> {
        artifact_type(artifact).map_err(|e| format!("publishing {}: {e}", artifact.display()))?;
        Ok(Self {
            staged,
            artifact,
            undo: None,
        })
    }

    fn install(&mut self, backups: &Path, created: &Path) -> io::Result<()> {
        let name = self.artifact.file_name().unwrap();
        let undo = if let Some(kind) = artifact_type(self.artifact)? {
            let backup = backups.join(name);
            // A hard link keeps the old file visible until replacement. Moving it also
            // preserves symlinks verbatim and works on filesystems without hard links.
            if !kind.is_file() || fs::hard_link(self.artifact, &backup).is_err() {
                fs::rename(self.artifact, &backup)?;
                self.undo = Some(Undo::Restore(backup.clone()));
                // If another writer changed the entry during the move, roll it back before installing anything over it.
                if fs::symlink_metadata(&backup)?.file_type() != kind {
                    return Err(io::Error::other("output changed type during publication"));
                }
            }
            Undo::Restore(backup)
        } else {
            let record = created.join(name);
            fs::File::create_new(&record)?;
            Undo::Withdraw(record)
        };
        fs::rename(self.staged, self.artifact)?;
        self.undo = Some(undo);
        Ok(())
    }
}

impl Staging {
    pub(crate) fn create(directory: &Path) -> Result<Self> {
        fs::create_dir_all(directory)?;
        for attempt in 0.. {
            let path = directory.join(format!(".shuttle-{}-{attempt}", process::id()));
            match fs::create_dir(&path) {
                Ok(()) => return Ok(Self { path, keep: false }),
                Err(error) if error.kind() == ErrorKind::AlreadyExists => continue,
                Err(error) => return Err(error.into()),
            }
        }
        unreachable!()
    }

    fn begin_publication(&self) -> io::Result<(PathBuf, PathBuf)> {
        let backups = self.path.join("previous");
        let created = self.path.join("created");
        fs::create_dir(&backups)?;
        fs::create_dir(&created)?;
        fs::File::create_new(self.path.join(PUBLISHING))?;
        Ok((backups, created))
    }

    pub(crate) fn publish(
        mut self,
        output_root: &Path,
        outputs: &[(PathBuf, PathBuf)],
    ) -> Result<()> {
        let _lock = lock_directory(output_root)?;
        recover(self.path.parent().unwrap())?;

        if let [(staged, artifact)] = outputs {
            return artifact_type(artifact)
                .and_then(|_| fs::rename(staged, artifact))
                .map_err(|e| format!("publishing {}: {e}", artifact.display()).into());
        }

        let mut replacements = outputs
            .iter()
            .map(|(staged, artifact)| Replacement::prepare(staged, artifact))
            .collect::<Result<Vec<_>>>()?;
        let marker = self.path.join(PUBLISHING);
        let (backups, created) = self.begin_publication()?;
        let result = replacements
            .iter_mut()
            .try_for_each(|entry| {
                entry
                    .install(&backups, &created)
                    .map_err(|e| format!("publishing {}: {e}", entry.artifact.display()))
            })
            .and_then(|_| {
                fs::remove_file(&marker)
                    .map_err(|e| format!("committing {}: {e}", self.path.display()))
            });
        if let Err(message) = result {
            let message = self.rollback(&replacements, &backups, message);
            if !self.keep {
                fs::remove_file(&marker)?;
            }
            return Err(message.into());
        }
        Ok(())
    }

    fn rollback(
        &mut self,
        replacements: &[Replacement<'_>],
        backups: &Path,
        mut message: String,
    ) -> String {
        for entry in replacements.iter().rev() {
            let Some(undo) = &entry.undo else { continue };
            if let Err(e) = undo.apply(entry.artifact) {
                self.keep = true;
                message.push_str(&format!("\nrestoring {}: {e}", entry.artifact.display()));
            }
        }
        if self.keep {
            message.push_str(&format!(
                "\nprevious artifacts retained in {}",
                backups.display()
            ));
        }
        message
    }
}

impl Drop for Staging {
    fn drop(&mut self) {
        if !self.keep && !self.path.join(PUBLISHING).try_exists().unwrap_or(true) {
            let _ = fs::remove_dir_all(&self.path);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[track_caller]
    fn assert_absent(path: &Path) {
        match path.try_exists() {
            Ok(false) => {}
            Ok(true) => panic!("{} still exists", path.display()),
            Err(e) => panic!("checking {} after rollback: {e}", path.display()),
        }
    }

    #[test]
    fn a_prebuilt_reader_recovers_an_interrupted_publication() -> Result<()> {
        const CHILD: &str = "SHUTTLE_TEST_INTERRUPTED_PUBLICATION";
        if let Some(root) = std::env::var_os(CHILD) {
            let root = Path::new(&root);
            let directory = root.join("target");
            let _lock = lock_directory(root)?;
            let staging = Staging::create(&directory)?;
            let (backups, created) = staging.begin_publication()?;
            for name in ["old.o", "new.o"] {
                let staged = staging.path.join(name);
                fs::write(&staged, b"unfinished")?;
                Replacement::prepare(&staged, &directory.join(name))?
                    .install(&backups, &created)?;
            }
            // Exit between renames, without unwinding or releasing the lock in Rust.
            process::exit(19);
        }
        let work = Staging::create(&std::env::temp_dir())?;
        let directory = work.path.join("target");
        fs::create_dir(&directory)?;
        fs::write(directory.join("old.o"), b"published")?;
        let result = process::Command::new(std::env::current_exe()?)
            .args([
                "--exact",
                "staging::tests::a_prebuilt_reader_recovers_an_interrupted_publication",
            ])
            .env(CHILD, &work.path)
            .output()?;
        assert_eq!(
            result.status.code(),
            Some(19),
            "{}",
            String::from_utf8_lossy(&result.stdout)
        );
        assert_eq!(fs::read(directory.join("old.o"))?, b"unfinished");
        assert!(directory.join("new.o").is_file());
        drop(read_published(&directory)?);
        assert_eq!(fs::read(directory.join("old.o"))?, b"published");
        assert_absent(&directory.join("new.o"));
        assert!(unfinished(&directory)?.is_empty());
        Ok(())
    }

    #[test]
    fn a_late_rename_failure_restores_replacements_and_removes_new_files() {
        let work = Staging::create(&std::env::temp_dir()).expect("creating test workspace");
        let directory = work.path.join("target");
        let staging = Staging::create(&directory).expect("creating staging directory");
        let staging_path = staging.path.clone();
        let outputs =
            ["old", "new", "last"].map(|name| (staging.path.join(name), directory.join(name)));
        fs::write(&outputs[0].1, b"previous").expect("writing old output");
        fs::write(&outputs[2].1, b"last good").expect("writing last output");
        fs::write(&outputs[0].0, b"replacement").expect("staging replacement");
        fs::write(&outputs[1].0, b"first build").expect("staging new output");
        // The last staged file is missing. Its rename fails after the first two succeed.
        let error = staging.publish(&work.path, &outputs).unwrap_err();
        assert!(
            error
                .to_string()
                .contains(&outputs[2].1.display().to_string()),
            "{error}"
        );
        assert_eq!(
            fs::read(&outputs[0].1).expect("reading restored output"),
            b"previous"
        );
        assert_absent(&outputs[1].1);
        assert_eq!(
            fs::read(&outputs[2].1).expect("reading last output"),
            b"last good"
        );
        assert_absent(&staging_path);
    }

    #[test]
    fn rollback_releases_the_output_name_while_a_reader_is_open() -> Result<()> {
        let work = Staging::create(&std::env::temp_dir())?;
        let directory = work.path.join("target");
        let mut staging = Staging::create(&directory)?;
        let (backups, created) = staging.begin_publication()?;
        let staged = staging.path.join("new");
        let output = directory.join("new");
        fs::write(&staged, b"unfinished")?;
        let mut entry = Replacement::prepare(&staged, &output)?;
        entry.install(&backups, &created)?;

        // A scanner can open the first output before a later rename fails.
        let reader = fs::File::open(&output)?;
        let message = staging.rollback(&[entry], &backups, "publish failed".into());
        assert_eq!(message, "publish failed");
        assert_absent(&output);
        assert_eq!(fs::read(created.join("new"))?, b"unfinished");
        drop(reader);

        // A process exit before the marker is cleared must be recoverable.
        recover(&directory)?;
        assert_absent(&staging.path);
        fs::File::create_new(&output)?;
        Ok(())
    }

    #[test]
    fn a_blocked_restore_keeps_the_backup_and_undoes_the_other_replacements() -> Result<()> {
        let work = Staging::create(&std::env::temp_dir())?;
        let mut staging = Staging::create(&work.path)?;
        let backups = staging.path.join("previous");
        fs::create_dir(&backups)?;
        let created = staging.path.join("created");
        fs::create_dir(&created)?;
        let old = work.path.join("app");
        let new = work.path.join("new");
        let staged_new = staging.path.join("new");
        let staged_old = staging.path.join("app");
        fs::write(&old, b"last good")?;
        fs::write(&staged_new, b"first build")?;
        fs::write(&staged_old, b"replacement")?;
        let mut replacements = [
            Replacement::prepare(&staged_new, &new)?,
            Replacement::prepare(&staged_old, &old)?,
        ];
        for entry in &mut replacements {
            entry.install(&backups, &created)?;
        }
        // Another writer has put a directory where the executable must be restored.
        fs::remove_file(&old)?;
        fs::create_dir(&old)?;
        fs::write(old.join("keep"), b"user file")?;
        let message = staging.rollback(&replacements, &backups, "publication failed".into());
        drop(staging);
        assert!(message.contains(&old.display().to_string()));
        assert!(message.contains(&backups.display().to_string()));
        assert_eq!(fs::read(backups.join("app"))?, b"last good");
        assert_eq!(fs::read(old.join("keep"))?, b"user file");
        assert_absent(&new);
        Ok(())
    }

    #[test]
    fn a_destination_that_becomes_a_directory_stays_in_place() -> Result<()> {
        let work = Staging::create(&std::env::temp_dir())?;
        let staging = Staging::create(&work.path)?;
        let backups = staging.path.join("previous");
        fs::create_dir(&backups)?;
        let artifact = work.path.join("app");
        let staged = staging.path.join("app");
        fs::write(&artifact, b"previous")?;
        fs::write(&staged, b"replacement")?;
        let mut entry = Replacement::prepare(&staged, &artifact)?;
        fs::remove_file(&artifact)?;
        fs::create_dir(&artifact)?;
        fs::write(artifact.join("keep"), b"user file")?;
        assert!(entry.install(&backups, &staging.path).is_err());
        assert!(entry.undo.is_none());
        drop(staging);
        assert_eq!(fs::read(artifact.join("keep"))?, b"user file");
        Ok(())
    }

    #[test]
    fn a_failed_publisher_cannot_undo_a_concurrent_single_target_build() -> Result<()> {
        use std::sync::{Barrier, mpsc};
        use std::time::Duration;

        let work = Staging::create(&std::env::temp_dir())?;
        let directory = work.path.join("target");
        let shared = directory.join("app");
        let single = Staging::create(&directory)?;
        let multiple = Staging::create(&directory)?;
        let good = [(single.path.join("app"), shared.clone())];
        let bad = [
            (multiple.path.join("app"), shared.clone()),
            (multiple.path.join("missing"), directory.join("other")),
        ];
        fs::write(&good[0].0, b"successful build")?;
        fs::write(&bad[0].0, b"incomplete build")?;

        fs::write(&shared, b"published")?;
        drop(lock_directory(&work.path)?);
        let lock = read_published(&directory)?.unwrap();
        let ready = Barrier::new(3);
        let (done, finished) = mpsc::channel();
        std::thread::scope(|scope| {
            scope.spawn(|| {
                ready.wait();
                let result = single.publish(&work.path, &good);
                done.send(()).unwrap();
                result.unwrap();
            });
            scope.spawn(|| {
                ready.wait();
                let result = multiple.publish(&work.path, &bad);
                done.send(()).unwrap();
                result.unwrap_err();
            });
            ready.wait();
            let waiting = finished.recv_timeout(Duration::from_millis(100));
            assert_eq!(fs::read(&shared).unwrap(), b"published");
            drop(lock);
            assert_eq!(waiting, Err(mpsc::RecvTimeoutError::Timeout));
        });
        assert_eq!(fs::read(shared)?, b"successful build");
        assert_absent(&bad[1].1);
        Ok(())
    }

    #[cfg(unix)]
    #[test]
    fn rollback_restores_a_relative_symlink_including_a_dangling_one() -> Result<()> {
        use std::os::unix::fs::symlink;

        let work = Staging::create(&std::env::temp_dir())?;
        let directory = work.path.join("target");
        let staging = Staging::create(&directory)?;
        let outputs = ["link", "dangling", "last"]
            .map(|name| (staging.path.join(name), directory.join(name)));
        fs::write(directory.join("original"), b"previous")?;
        symlink("original", &outputs[0].1)?;
        symlink("absent", &outputs[1].1)?;
        fs::write(&outputs[0].0, b"replacement")?;
        fs::write(&outputs[1].0, b"replacement")?;
        assert!(staging.publish(&work.path, &outputs).is_err());
        assert_eq!(fs::read_link(&outputs[0].1)?, Path::new("original"));
        assert_eq!(fs::read_link(&outputs[1].1)?, Path::new("absent"));
        assert_eq!(fs::read(&outputs[0].1)?, b"previous");
        assert!(!directory.join("absent").try_exists()?);
        Ok(())
    }
}
