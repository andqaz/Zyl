fn main() -> anyhow::Result<()> {
    use std::io::{BufRead, Read};
    let path = std::env::current_exe()?;
    let encrypted = zyl_rs::sfx::encrypted(&path)?;
    let args: Vec<_> = std::env::args_os().skip(1).collect();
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
        &path,
        std::path::Path::new(&args[1]),
        encrypted.then_some(pass.as_slice()),
    )
}
