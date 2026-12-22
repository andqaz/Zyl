// SPDX-License-Identifier: MIT
//! Console extraction shared by the CLI stub and the desktop SFX launcher.
//! Passwords arrive only on standard input and are cleared after extraction.

/// Extracts to the explicit destination or returns an argument, input or archive error.
pub(crate) fn extract(
    path: &std::path::Path,
    encrypted: bool,
    args: &[std::ffi::OsString],
) -> anyhow::Result<()> {
    use std::io::{BufRead, Read};
    anyhow::ensure!(args.len() == 2 && args[0] == "--extract-to");
    let mut pass = zeroize::Zeroizing::new(vec![]);
    if encrypted {
        std::io::stdin()
            .lock()
            .take(4099)
            .read_until(10, &mut pass)?;
        while matches!(pass.last(), Some(10 | 13)) {
            pass.pop();
        }
    }
    zyl_rs::sfx::extract(
        path,
        std::path::Path::new(&args[1]),
        encrypted.then_some(pass.as_slice()),
    )
}
