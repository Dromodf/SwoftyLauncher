//! Overcooked 2: found on Steam and the Epic Games Launcher, its own addon store under
//! `<data>/games/overcooked_2/`, Play that starts it with the Swofty Core for Overcooked 2, and custom levels the
//! launcher lists, shares and sends to the running core.

pub mod addons;
pub mod core_dir;
pub mod folders;
pub mod inbox;
pub mod launch;
pub mod levels;
pub mod manifest;
pub mod placed;
pub mod proton;
pub mod session;

#[cfg(test)]
mod tests;

use std::path::{Path, PathBuf};

use super::detect::ByStores;
use super::{Addons, GameDef, Installed, Launch, Listing, Loader, Started};
use crate::catalog::requires::Event;
use crate::catalog::{self, Addon, Version};
use crate::manifest::AddonManifest;
use crate::{Error, Result};

pub static DEF: GameDef = GameDef {
    info: &swofty_addon::game::OVERCOOKED_2,
    addon_kinds: &[],
    online: false,
    time_trial: false,
    levels: true,
    detect: &ByStores,
    build: None,
    loader: Some(&Doorstop),
    launch: Some(&Direct),
    addons: Some(&Shelf),
};

/// The Swofty Core, loaded into the game's Mono runtime by Unity Doorstop.
pub struct Doorstop;

impl Loader for Doorstop {
    fn core_dir(&self) -> Option<PathBuf> {
        core_dir::find().map(|c| c.0)
    }
}

/// Starts the game's exe itself with Doorstop's environment, not through a store.
pub struct Direct;

impl Launch for Direct {
    fn start(&self, root: &Path, game_dir: &Path) -> Result<Started> {
        start(
            root,
            game_dir,
            &launch::Host::for_copy(game_dir, root)?,
            &crate::updates::release::current_version().to_string(),
            None,
        )
    }

    fn start_level(&self, root: &Path, game_dir: &Path, level: &Path) -> Result<Started> {
        levels::read(level)?;
        start(
            root,
            game_dir,
            &launch::Host::for_copy(game_dir, root)?,
            &crate::updates::release::current_version().to_string(),
            Some(level),
        )
    }

    fn running_session(&self, root: &Path) -> Option<PathBuf> {
        running_session(&addons::Store::new(root))
    }

    fn tidy(&self, root: &Path) -> Vec<String> {
        placed::sweep_here(&addons::Store::new(root)).lines()
    }
}

/// Writes the session, places what the launch needs and spawns the game; `play_level` is a level folder the core
/// plays once the main menu shows. What an unfinished session left in the game folder comes out first, and a
/// game this data folder started that is still running is not started again.
pub fn start(
    root: &Path,
    game_dir: &Path,
    host: &launch::Host,
    launcher: &str,
    play_level: Option<&Path>,
) -> Result<Started> {
    start_with(&core_dir::require()?, root, game_dir, host, launcher, play_level)
}

/// [`start`] with the core in `core`.
pub fn start_with(
    core: &core_dir::CoreDir,
    root: &Path,
    game_dir: &Path,
    host: &launch::Host,
    launcher: &str,
    play_level: Option<&Path>,
) -> Result<Started> {
    let build = launch::build_in(game_dir, host)?;
    let store = addons::Store::new(root);
    let swept = placed::sweep_here(&store);
    for line in swept.lines() {
        eprintln!("swofty-core: overcooked 2: {line}");
    }
    if let Some(running) = running_session(&store) {
        return Err(Error::Other(format!(
            "{} is already running from this launcher (session {}); close it first",
            DEF.info.name,
            running.display()
        )));
    }
    if let Some(proton) = &host.proton {
        proton::ensure(proton)?;
    }
    let written = session::write(
        &store,
        game_dir,
        launcher,
        catalog::now_secs(),
        play_level,
        build.paths(),
    )?;
    let plan = launch::plan(game_dir, core, &written.path, host)?;
    let mut record = placed::Record::of(&plan)?;
    let recorded = !record.files.is_empty();
    if recorded {
        record.write(&written.dir)?;
    }
    let placed = match plan.place() {
        Ok(placed) => placed,
        Err(e) => {
            std::fs::remove_file(placed::record_path(&written.dir)).ok();
            return Err(e);
        }
    };
    let child = match plan.spawn(&written.dir.join(session::OUTPUT_FILE)) {
        Ok(child) => child,
        Err(e) => {
            placed::take_out(&written.dir);
            return Err(e);
        }
    };
    if recorded {
        record.pid = Some(child.id());
        if let Err(e) = record.write(&written.dir) {
            eprintln!("swofty-core: overcooked 2: {e}");
        }
    }
    Ok(Started {
        child,
        session: written.dir.clone(),
        exe: plan.exe,
        placed,
        record: recorded.then(|| placed::record_path(&written.dir)),
    })
}

/// The pids of every Overcooked 2 running on this computer, either build, from any launcher or none.
pub fn running_pids() -> Vec<u32> {
    let mut pids = crate::platform::process::running_named(launch::LINUX_EXE);
    pids.extend(crate::platform::process::running_named(launch::WINDOWS_EXE));
    pids
}

/// The session folders of the Overcooked 2 games running now that a launcher or the CLI started from the data
/// folder of `store`: read from the session each game process was given where the system shows it (Linux, the
/// Windows build under Proton too), else from the process each session recorded (Windows).
pub fn running_sessions(store: &addons::Store) -> Vec<PathBuf> {
    let Ok(sessions) = std::path::absolute(store.sessions_dir()) else {
        return Vec::new();
    };
    let mut found: Vec<PathBuf> = running_pids()
        .into_iter()
        .filter_map(|pid| crate::platform::process::env_of(pid, session::ENV))
        .map(|file| launch::Paths::read(&file))
        .filter_map(|file| file.parent().map(Path::to_path_buf))
        .filter(|dir| dir.starts_with(&sessions) && dir.join(session::SESSION_FILE).is_file())
        .collect();
    if cfg!(windows) {
        found.extend(
            placed::recorded(store)
                .into_iter()
                .filter(|dir| placed::Record::read(dir).is_some_and(|r| placed::pid_runs(&r)))
                .map(|dir| std::path::absolute(&dir).unwrap_or(dir)),
        );
    }
    found.sort();
    found.dedup();
    found
}

/// The session folder of an Overcooked 2 running now that a launcher or the CLI started from the data folder of
/// `store`.
pub fn running_session(store: &addons::Store) -> Option<PathBuf> {
    running_sessions(store).into_iter().next()
}

/// The Overcooked 2 addon store as the games seam offers it.
pub struct Shelf;

impl Addons for Shelf {
    fn dir(&self, root: &Path) -> PathBuf {
        addons::Store::new(root).dir
    }

    fn addons_dir(&self, root: &Path) -> PathBuf {
        addons::Store::new(root).addons_dir()
    }

    fn list(&self, root: &Path) -> Listing {
        addons::Store::new(root).listing()
    }

    fn install(&self, root: &Path, src: &Path) -> Vec<Result<Installed>> {
        addons::Store::new(root)
            .install(src)
            .into_iter()
            .map(|r| r.map(|a| addons::installed(&a)))
            .collect()
    }

    fn set_enabled(&self, root: &Path, id: &str, on: bool) -> Result<()> {
        addons::Store::new(root).set_enabled(id, on)
    }

    fn uninstall(&self, root: &Path, id: &str) -> Result<()> {
        addons::Store::new(root).uninstall(id)
    }

    fn feed(&self, root: &Path) -> catalog::Feed {
        catalog::Feed::game(DEF.info.id, addons::Store::new(root).catalog_path())
    }

    fn install_listed(
        &self,
        root: &Path,
        addon: &Addon,
        v: &Version,
        progress: &dyn Fn(Event),
    ) -> Result<Vec<AddonManifest>> {
        if !v.game.is_empty() && v.game != DEF.info.id {
            return Err(Error::Other(format!(
                "the registry lists {} {} for {}, not {}",
                addon.id, v.version, v.game, DEF.info.name
            )));
        }
        addons::Store::new(root).install_listed(root, addon, v, progress)
    }
}
