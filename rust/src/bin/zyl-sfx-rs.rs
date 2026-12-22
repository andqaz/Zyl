// SPDX-License-Identifier: MIT
//! Console SFX entry point. Never extracts without an explicit destination.
#[path = "sfx/command.rs"]
mod command;

fn main() -> anyhow::Result<()> {
    let path = std::env::current_exe()?;
    let encrypted = zyl_rs::sfx::encrypted(&path)?;
    let args = std::env::args_os().skip(1).collect::<Vec<_>>();
    command::extract(&path, encrypted, &args)
}
