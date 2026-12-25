//! What the launcher knows of an install's game version: the FFXiMain.dll builds host64 can run
//! (resources/host64-builds.json, from xi-on-anything). Anything finer, such as the install's own
//! version files and bringing it up to date, is the account provider's (docs/provider.md).

use sha2::{Digest, Sha256};
use std::path::{Path, PathBuf};
use std::sync::Mutex;
use std::time::SystemTime;

/// The FFXiMain.dll builds host64 can run (resources/host64-builds.json, from xi-on-anything).
#[derive(serde::Deserialize)]
struct Builds {
    builds: Vec<Build>,
}

#[derive(serde::Deserialize)]
struct Build {
    sha256: String,
    version: String,
    /// the build's label in xi-on-anything (meta/builds.json's key, a date)
    date: String,
}

fn builds() -> Vec<Build> {
    serde_json::from_str::<Builds>(include_str!("../../resources/host64-builds.json"))
        .map(|b| b.builds)
        .unwrap_or_default()
}

/// Hashes already made, by file, size and time changed: a Play asks several times.
static HASHES: Mutex<Vec<(PathBuf, u64, Option<SystemTime>, String)>> = Mutex::new(Vec::new());

pub fn ffximain_sha256(game_path: &Path) -> Result<String, String> {
    let file = game_path.join("FFXiMain.dll");
    let meta = std::fs::metadata(&file).map_err(|e| format!("cannot read FFXiMain.dll: {e}"))?;
    let (len, time) = (meta.len(), meta.modified().ok());
    let mut known = HASHES.lock().unwrap_or_else(|e| e.into_inner());
    if let Some(h) = known.iter().find(|h| h.0 == file && h.1 == len && h.2 == time && time.is_some()) {
        return Ok(h.3.clone());
    }
    let data = std::fs::read(&file).map_err(|e| format!("cannot read FFXiMain.dll: {e}"))?;
    let sha: String = Sha256::digest(&data).iter().map(|b| format!("{b:02x}")).collect();
    known.retain(|h| h.0 != file);
    known.push((file, len, time, sha.clone()));
    Ok(sha)
}

/// The version host64 knows this install's FFXiMain.dll as, or None when it does not know it
/// (then it cannot run it either).
pub fn host64_version(game_path: &Path) -> Result<Option<String>, String> {
    let sha = ffximain_sha256(game_path)?;
    Ok(builds().into_iter().find(|b| b.sha256 == sha).map(|b| b.version))
}

/// The xi-on-anything build label (a date) of this install's FFXiMain.dll, or None when unknown:
/// what the client has to be built for (installer.rs).
pub fn host64_build(game_path: &Path) -> Result<Option<String>, String> {
    let sha = ffximain_sha256(game_path)?;
    Ok(builds().into_iter().find(|b| b.sha256 == sha).map(|b| b.date))
}

/// Whether host64 knows a build of game version `version`.
pub fn knows(version: &str) -> bool {
    builds().iter().any(|b| b.version == version)
}

/// The newest build label host64 knows.
pub fn newest_build() -> Option<String> {
    builds().into_iter().map(|b| b.date).max()
}

/// What the install holds: the provider's reading of its version files when it has one, else what
/// host64 knows FFXiMain.dll as.
pub fn installed_version(game_path: &Path) -> Option<String> {
    crate::provider::game_installed(game_path).or_else(|| host64_version(game_path).ok().flatten())
}

/// Whether version `a` is at least `b`: the same length, and not before it.
pub fn at_least(a: &str, b: &str) -> bool {
    a.len() == b.len() && a >= b
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn versions_compare() {
        assert!(at_least("30260805_0", "30260805_0"));
        assert!(!at_least("30260805_0", "30260904_1"));
        assert!(at_least("30260904_1", "30260805_0"));
        assert!(!at_least("3026080_0", "30260805_0"));
    }
}
