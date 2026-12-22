//! Загрузка метаданных стабильного выпуска. Адрес и имя пакета строятся
//! только из доверенного репозитория, версии и текущей архитектуры.
use anyhow::{Context, Result, bail, ensure};
use serde::Deserialize;
use sha2::{Digest, Sha256};
use std::{
    io::{Read, Write},
    path::Path,
    process::{Command, Stdio},
};

const API: &str = "https://api.github.com/repos/andqaz/Zyl/releases/latest";
const BASE: &str = "https://github.com/andqaz/Zyl/releases/download";
const MAX: u64 = 512 << 20;
#[derive(Deserialize)]
struct Release {
    tag_name: String,
    draft: bool,
    prerelease: bool,
    assets: Vec<Asset>,
}
#[derive(Deserialize)]
pub(super) struct Asset {
    pub name: String,
    size: u64,
    digest: Option<String>,
    browser_download_url: String,
}
fn version(text: &str) -> Option<[u32; 3]> {
    let mut parts = text.split('.');
    let mut out = [0; 3];
    for n in &mut out {
        let s = parts.next()?;
        *n = s.parse().ok()?;
        if n.to_string() != s {
            return None;
        }
    }
    parts.next().is_none().then_some(out)
}
fn filename(v: &str) -> Result<String> {
    let arch = match std::env::consts::ARCH {
        "x86_64" => "amd64",
        "aarch64" => "arm64",
        _ => bail!("unsupported architecture"),
    };
    let (os, ext) = if cfg!(target_os = "macos") {
        ("macOS", "dmg")
    } else {
        ("linux", "deb")
    };
    Ok(format!("Zyl-{v}-{os}-{arch}.{ext}"))
}
fn choose(r: Release, current: &str) -> Result<Option<(String, Asset)>> {
    let Some(v) = r.tag_name.strip_prefix('v') else {
        return Ok(None);
    };
    if r.draft || r.prerelease || version(v) <= version(current) {
        return Ok(None);
    }
    let name = filename(v)?;
    let mut matching = r.assets.into_iter().filter(|a| a.name == name);
    let asset = matching.next().context("release package unavailable")?;
    ensure!(
        matching.next().is_none()
            && (1..=MAX).contains(&asset.size)
            && asset.browser_download_url == format!("{BASE}/{}/{name}", r.tag_name),
        "invalid release metadata"
    );
    let h = asset
        .digest()?
        .strip_prefix("sha256:")
        .context("missing SHA-256")?;
    ensure!(
        h.len() == 64 && h.bytes().all(|b| b.is_ascii_hexdigit()),
        "invalid digest"
    );
    Ok(Some((r.tag_name, asset)))
}
fn request<T>(url: &str, read: impl FnOnce(&mut dyn Read) -> Result<T>) -> Result<T> {
    let mut cmd = if Path::new("/usr/bin/curl").is_file() {
        let mut c = Command::new("/usr/bin/curl");
        c.args([
            "-q",
            "--proto",
            "=https",
            "--proto-redir",
            "=https",
            "--fail",
            "--location",
            "--silent",
            "--show-error",
            "--max-time",
            "180",
            "--connect-timeout",
            "15",
        ]);
        c
    } else {
        let mut c = Command::new("/usr/bin/wget");
        c.args([
            "--no-config",
            "--https-only",
            "--tries=1",
            "--timeout=30",
            "--no-hsts",
            "-qO-",
        ]);
        c
    };
    let mut child = cmd
        .arg(url)
        .stdin(Stdio::null())
        .stdout(Stdio::piped())
        .spawn()?;
    let mut pipe = child.stdout.take().context("download pipe")?;
    let value = read(&mut pipe);
    drop(pipe);
    if value.is_err() {
        let _ = child.kill();
    }
    let status = child.wait()?;
    let value = value?;
    ensure!(status.success(), "release download failed");
    Ok(value)
}
pub(super) fn latest() -> Result<Option<(String, Asset)>> {
    let current = option_env!("ZYL_PRODUCT_VERSION").context("missing product version")?;
    ensure!(version(current).is_some());
    request(API, |stream| {
        let mut data = Vec::new();
        stream.take((2 << 20) + 1).read_to_end(&mut data)?;
        ensure!(data.len() <= 2 << 20, "release metadata too large");
        choose(serde_json::from_slice(&data)?, current)
    })
}
impl Asset {
    pub(super) fn digest(&self) -> Result<&str> {
        self.digest.as_deref().context("missing digest")
    }
    fn copy(&self, input: &mut dyn Read, file: &mut std::fs::File) -> Result<()> {
        let mut hash = Sha256::new();
        let mut buf = [0; 65536];
        let mut count = 0;
        loop {
            let n = input.read(&mut buf)?;
            if n == 0 {
                break;
            }
            count += n as u64;
            ensure!(count <= self.size, "oversized download");
            hash.update(&buf[..n]);
            file.write_all(&buf[..n])?;
        }
        ensure!(
            count == self.size
                && self
                    .digest()?
                    .eq_ignore_ascii_case(&format!("sha256:{:x}", hash.finalize())),
            "release integrity error"
        );
        file.sync_all()?;
        Ok(())
    }
    #[cfg(target_os = "macos")]
    pub(super) fn stage(&self, source: &Path, output: &Path) -> Result<()> {
        self.copy(
            &mut std::fs::File::open(source)?,
            &mut std::fs::File::create_new(output)?,
        )
    }
    pub(super) fn download(&self, dest: &Path) -> Result<()> {
        let mut tmp = tempfile::NamedTempFile::new_in(crate::parent(dest)?)?;
        request(&self.browser_download_url, |stream| {
            self.copy(stream, tmp.as_file_mut())
        })?;
        tmp.persist_noclobber(dest)?;
        Ok(())
    }
}
#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn validate_release() -> Result<()> {
        let name = filename("2.0.1")?;
        let data = serde_json::json!({"tag_name":"v2.0.1","draft":false,"prerelease":false,
        "assets":[{"name":name,"size":3,"digest":format!("sha256:{:x}",Sha256::digest(b"abc")),
        "browser_download_url":format!("{BASE}/v2.0.1/{name}")}]});
        let select = |v| choose(serde_json::from_value(v)?, "2.0.0");
        let (_, a) = select(data.clone())?.unwrap();
        for bytes in ["abc", "abd", "ab", "abcd"] {
            assert_eq!(
                a.copy(&mut bytes.as_bytes(), &mut tempfile::tempfile()?)
                    .is_ok(),
                bytes == "abc"
            );
        }
        for tag in ["v1.9.9", "v2.0.0", "v2.0.01", "v2.0.1/../a", "2.0.2"] {
            let mut bad = data.clone();
            bad["tag_name"] = tag.into();
            assert!(select(bad)?.is_none());
        }
        let mut bad = data.clone();
        bad["assets"][0]["browser_download_url"] = "https://example.org".into();
        assert!(select(bad).is_err());
        Ok(())
    }
}
