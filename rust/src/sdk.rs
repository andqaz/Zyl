//! Native file API shared by Rust applications and the ZYL SDK.
//! Operations use independent readers. A visitor or writer can receive data before
//! final verification and must discard it if the operation returns an error.
pub use crate::{catalog::Entry, edit::Change, session::Options};
use anyhow::{Result, ensure};
use std::{
    io::Write,
    path::{Path, PathBuf},
    sync::Arc,
};
use zeroize::Zeroizing;

impl Default for Options {
    fn default() -> Self {
        Self {
            level: 5,
            dense: false,
            solid: false,
            binary: false,
            volume: 0,
            parity: None,
            verify: false,
            resume: false,
        }
    }
}

/// An inexpensive archive handle. Clones share the password until the last drop.
#[derive(Clone)]
pub struct Archive {
    path: PathBuf,
    password: Option<Arc<Zeroizing<String>>>,
}
impl Archive {
    /// Selects a file or the first volume without opening it.
    pub fn open(path: impl Into<PathBuf>) -> Self {
        Self {
            path: path.into(),
            password: None,
        }
    }
    /// Returns a protected handle. Empty, multiline or oversized secrets are rejected.
    pub fn with_password(&self, password: impl Into<String>) -> Result<Self> {
        let value = Zeroizing::new(password.into());
        ensure!(
            (1..=4096).contains(&value.len()) && !value.contains(['\0', '\r', '\n']),
            "invalid password"
        );
        Ok(Self {
            path: self.path.clone(),
            password: Some(Arc::new(value)),
        })
    }
    fn secret(&self) -> Option<&[u8]> {
        self.password.as_ref().map(|s| s.as_bytes())
    }
    /// Creates a snapshot or resumes a matching interrupted session. Returns the number of reused blocks.
    pub fn create(&self, source: &Path, options: Options) -> Result<usize> {
        crate::session::create(source, &self.path, options, self.secret())
    }
    /// Validates the complete stream without writing files.
    pub fn verify(&self) -> Result<()> {
        crate::unpack(&self.path, None, false, self.secret())
    }
    /// Visits entries in archive order. Returning an error aborts the scan.
    pub fn visit(&self, visitor: impl FnMut(Entry) -> Result<()>) -> Result<()> {
        crate::catalog::visit(&self.path, self.secret(), visitor)
    }
    /// Returns all entries after verification.
    pub fn list(&self) -> Result<Vec<Entry>> {
        crate::catalog::list(&self.path, self.secret())
    }
    /// Extracts to a new directory. Empty selection means all entries.
    pub fn extract(&self, target: &Path, names: &[String]) -> Result<()> {
        crate::catalog::extract(&self.path, target, names, self.secret())
    }
    /// Streams a complete member to a writer. Propagates write and decoding errors.
    pub fn copy(&self, member: &str, out: &mut dyn Write) -> Result<()> {
        crate::random::cat_with_password(&self.path, member, None, out, self.secret())
    }
    /// Streams the selected byte range without buffering the whole member.
    pub fn copy_range(
        &self,
        member: &str,
        offset: u64,
        length: u64,
        out: &mut dyn Write,
    ) -> Result<()> {
        ensure!(offset.checked_add(length).is_some(), "range overflow");
        crate::random::cat_with_password(
            &self.path,
            member,
            Some((offset, length)),
            out,
            self.secret(),
        )
    }
    /// Reads up to 64 MiB into memory. Use copy_range for larger requests.
    pub fn read_range(&self, member: &str, offset: u64, length: u64) -> Result<Vec<u8>> {
        ensure!(length <= 64 << 20, "range too large");
        let mut bytes = Vec::new();
        self.copy_range(member, offset, length, &mut bytes)?;
        Ok(bytes)
    }
    /// Writes recovery data to a new file using the requested parity count.
    pub fn protect(&self, target: &Path, parity: usize) -> Result<()> {
        crate::recovery::protect(&self.path, target, parity, self.secret())
    }
    /// Recovers to a new file. Fails if parity is insufficient.
    pub fn repair(&self, target: &Path) -> Result<()> {
        crate::recovery::repair(&self.path, target, self.secret())
    }
    /// Applies ordered edits to a new archive, preserving the source.
    pub fn edit(&self, target: &Path, changes: &[Change]) -> Result<()> {
        ensure!(!changes.is_empty(), "empty edit");
        crate::edit::apply(&self.path, target, changes, self.secret())
    }
    /// Rewrites to classic representation at a new path. Only plain input is accepted.
    pub fn classic(&self, target: &Path) -> Result<()> {
        crate::edit::apply(&self.path, target, &[], None)
    }
    /// Converts a verified archive into a new container. The same password
    /// protects the output. Conversion fails if the target cannot encrypt it.
    pub fn convert(&self, target: &Path, level: i32) -> Result<()> {
        ensure!(
            (0..=9).contains(&level),
            std::io::Error::from(std::io::ErrorKind::InvalidInput)
        );
        crate::jobs::convert(&self.path, target, level, self.secret(), true)
    }
    /// Runs any operation on a worker without requiring a particular async runtime.
    /// Dropping the future after scheduling does not cancel a pending file commit.
    pub async fn run<T: Send + 'static>(
        &self,
        work: impl FnOnce(Self) -> Result<T> + Send + 'static,
    ) -> Result<T> {
        let archive = self.clone();
        let (send, receive) = futures_channel::oneshot::channel();
        std::thread::Builder::new()
            .name("zyl-sdk".into())
            .spawn(move || {
                let _ = send.send(work(archive));
            })?;
        receive.await?
    }
}
