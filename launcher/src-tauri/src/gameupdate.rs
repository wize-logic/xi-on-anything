//! Updates an account's game files from PlayOnline when the player asks for it. The account
//! provider does the work (docs/provider.md, game.newest and game.update). This decides which
//! installs may be updated.

use crate::config::{Account, LauncherConfig};
use crate::{gamever, provider};
use std::path::{Path, PathBuf};

/// PlayOnline's own servers, as the provider's hooks name them.
const PLAYONLINE: &str = "";

#[derive(serde::Serialize)]
pub struct Check {
    /// empty when the install does not say
    installed: String,
    newest: String,
    current: bool,
    /// the launcher has a game for the newest version
    known: bool,
}

/// The game folder an account plays. A phone's account without one plays the app's own install.
fn folder(a: &Account) -> PathBuf {
    if a.game_path.is_empty() && cfg!(any(target_os = "android", target_os = "ios")) {
        return crate::gamefiles::game_dir(&crate::gamefiles::default_root());
    }
    PathBuf::from(&a.game_path)
}

/// The folder to update for `a`. Fails when an account that plays from it needs its server's own
/// client, which PlayOnline's files would break.
fn target(cfg: &LauncherConfig, a: &Account) -> Result<PathBuf, String> {
    let game = folder(a);
    if game.as_os_str().is_empty() || !game.join("FFXiMain.dll").exists() {
        return Err("This account has no game install. Set its FINAL FANTASY XI folder first.".into());
    }
    let real = |p: &Path| p.canonicalize().unwrap_or_else(|_| p.to_path_buf());
    let here = real(&game);
    let owner = cfg.accounts.iter().find(|x| x.profile.own_client() && real(&folder(x)) == here);
    match owner {
        Some(x) => Err(format!("{} uses this install and has its own game files. A PlayOnline update would break them.", x.profile.name())),
        None => Ok(game),
    }
}

/// Asks PlayOnline for the newest version. Changes nothing.
pub fn check(cfg: &LauncherConfig, a: &Account) -> Result<Check, String> {
    let game = target(cfg, a)?;
    let installed = provider::game_installed(&game).unwrap_or_default();
    let newest = provider::game_newest(&installed, PLAYONLINE)?;
    Ok(Check { known: gamever::knows(&newest.version), current: newest.current, newest: newest.version, installed })
}

/// Brings the install up to date and returns its version. Progress goes out as update-progress.
pub fn update(cfg: &LauncherConfig, a: &Account) -> Result<String, String> {
    let result = target(cfg, a).and_then(|game| provider::game_update(&game, PLAYONLINE));
    // the provider only says "updating": this ends the hold that keeps a phone's app running
    #[cfg(any(target_os = "android", target_os = "ios"))]
    {
        let end = match &result {
            Ok(_) => serde_json::json!({ "state": "updated" }),
            Err(e) => serde_json::json!({ "state": "error", "message": e }),
        };
        #[cfg(target_os = "android")]
        crate::android_game::game_state(&end);
        #[cfg(target_os = "ios")]
        crate::ios_game::game_state(&end);
    }
    result
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::config::Profile;

    fn account(id: &str, profile: Profile, game: &Path) -> Account {
        Account { id: id.into(), profile, game_path: game.to_string_lossy().into_owned(), ..Default::default() }
    }

    #[test]
    fn a_servers_own_client_is_never_updated() {
        let root = std::env::temp_dir().join(format!("xi-gameupdate-{}", std::process::id()));
        let (shared, alone) = (root.join("shared"), root.join("alone"));
        for d in [&shared, &alone] {
            std::fs::create_dir_all(d).unwrap();
            std::fs::write(d.join("FFXiMain.dll"), b"").unwrap();
        }
        let mut cfg = LauncherConfig::default();
        cfg.accounts = vec![
            account("a", Profile::None, &alone),
            account("b", Profile::None, &shared.join("")),
            account("c", Profile::Horizon, &shared),
            account("d", Profile::None, &root.join("missing")),
        ];
        let ok: Vec<bool> = cfg.accounts.iter().map(|a| target(&cfg, a).is_ok()).collect();
        std::fs::remove_dir_all(&root).unwrap();
        assert_eq!(ok, [true, false, false, false]);
    }
}
