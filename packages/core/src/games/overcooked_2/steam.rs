//! Starting Overcooked 2 through Steam, so Steam's overlay works in the game, and with it Invite Friends: Steam
//! only gives its overlay to a game it starts itself.
//!
//! On Windows, Play asks Steam for `-applaunch 728880` with the core's settings as the game's arguments
//! ([`launch::core_launch`]): Doorstop's `--doorstop-*`, `-logFile` and [`launch::SESSION_ARG`] naming the session
//! file. On Linux, Steam can't give one launch an environment of its own, so Overcooked 2's Steam launch option
//! runs the launcher's CLI around the game: `"<cli>" --game overcooked_2 run -- %command%`. Play leaves the
//! session it wrote in [`PENDING_FILE`] and asks Steam to start the game; the CLI that Steam runs takes it, puts in
//! what the core needs and becomes the game ([`wrap`]). Steam's own Play runs the CLI too, which then writes a
//! session of its own, so the game Steam's library starts loads the addons that are on as well.

use std::ops::Range;
use std::path::{Path, PathBuf};
use std::time::{Duration, Instant, SystemTime};

use serde::{Deserialize, Serialize};

use super::addons::Store;
use super::core_dir::{self, CoreDir};
use super::launch::{self, Build, LINUX_EXE, Os, WINDOWS_EXE};
use super::{placed, session};
use crate::game_folder::copies::same_dir;
use crate::games::{Exec, Followed, How, Note, Process, Setup, Started};
use crate::platform::ClientNote;
use crate::platform::steam::{self, GameInstall, LaunchOptionsChange, client};
use crate::{Error, Result};

pub const APP_ID: u32 = 728_880;
/// The launch Play left for Steam's launch option, in the game's data folder.
pub const PENDING_FILE: &str = "steam-launch.json";
/// How long a launch Play left waits for Steam to run the launch option.
pub const PENDING_LIFE: Duration = Duration::from_secs(180);
/// How long Play waits for the game Steam starts.
pub const FIND_TIMEOUT: Duration = Duration::from_secs(90);
/// What the launch option did last, in the game's data folder and in the session it played.
pub const LOG_FILE: &str = "steam-launch.log";
/// Why the launch option started the game without the core, in the session Play left.
pub const ERROR_FILE: &str = "steam-launch-error.txt";
pub const COMMAND: &str = "%command%";
/// The 32-bit Linux build, which Steam has a launch for too; Doorstop's Linux library is 64-bit only.
const LINUX_EXE_32: &str = "Overcooked2.x86";
/// A game found by its start time alone must have started this close to the request or after it.
const START_SLACK: Duration = Duration::from_secs(2);

/// The Steam install of Overcooked 2 when the copy in `game_dir` is Steam's.
pub fn steam_copy(game_dir: &Path) -> Option<GameInstall> {
    steam_copy_in(game_dir, &steam::steam_roots())
}

pub fn steam_copy_in(game_dir: &Path, roots: &[PathBuf]) -> Option<GameInstall> {
    roots
        .iter()
        .filter_map(|r| steam::find_app_in(r, APP_ID))
        .find(|g| same_dir(&g.dir, game_dir))
}

/// The launcher's part of Overcooked 2's Steam launch option, which goes before Steam's `%command%`: the CLI, and
/// the data folder when it isn't the default one.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Wrapper {
    pub cli: PathBuf,
    pub data_dir: Option<PathBuf>,
}

impl Wrapper {
    /// The wrapper for the launcher that runs the CLI `cli` with the data folder `root`.
    pub fn new(cli: &Path, root: &Path) -> Self {
        Self::with_default(cli, root, &crate::data::paths::platform_data_dir())
    }

    pub fn with_default(cli: &Path, root: &Path, default: &Path) -> Self {
        let abs = |p: &Path| std::path::absolute(p).unwrap_or_else(|_| p.to_path_buf());
        let root = abs(root);
        Self {
            cli: abs(cli),
            data_dir: (root != abs(default)).then_some(root),
        }
    }

    /// `"<cli>" [--data-dir "<data>"] --game overcooked_2 run --`.
    pub fn prefix(&self) -> String {
        let mut out = sh_quote(&self.cli.display().to_string());
        if let Some(data) = &self.data_dir {
            out += &format!(" --data-dir {}", sh_quote(&data.display().to_string()));
        }
        out + &format!(" --game {} run --", super::DEF.info.id)
    }

    /// The launch option for a player who has none of their own.
    pub fn text(&self) -> String {
        format!("{} {COMMAND}", self.prefix())
    }

    fn is(&self, found: &WrapperAt) -> bool {
        found.cli == self.cli.display().to_string()
            && found.data_dir.as_deref().map(PathBuf::from) == self.data_dir
    }
}

/// `text` in double quotes for `sh`, which Steam runs launch options with.
fn sh_quote(text: &str) -> String {
    let mut out = String::from('"');
    for c in text.chars() {
        if matches!(c, '"' | '\\' | '$' | '`') {
            out.push('\\');
        }
        out.push(c);
    }
    out.push('"');
    out
}

/// The words of a launch option as `sh` splits them at spaces, each with the bytes it covers.
fn words(text: &str) -> Vec<(String, Range<usize>)> {
    let mut out = Vec::new();
    let mut chars = text.char_indices().peekable();
    while let Some(&(start, c)) = chars.peek() {
        if c.is_whitespace() {
            chars.next();
            continue;
        }
        let mut word = String::new();
        let mut end = start;
        while let Some(&(at, c)) = chars.peek() {
            if c.is_whitespace() {
                break;
            }
            chars.next();
            end = at + c.len_utf8();
            match c {
                '\'' => {
                    for (at, c) in chars.by_ref() {
                        end = at + c.len_utf8();
                        if c == '\'' {
                            break;
                        }
                        word.push(c);
                    }
                }
                '"' => {
                    while let Some((at, c)) = chars.next() {
                        end = at + c.len_utf8();
                        match c {
                            '"' => break,
                            '\\' => match chars.peek() {
                                Some(&(at, n)) if matches!(n, '"' | '\\' | '$' | '`') => {
                                    chars.next();
                                    end = at + n.len_utf8();
                                    word.push(n);
                                }
                                _ => word.push('\\'),
                            },
                            c => word.push(c),
                        }
                    }
                }
                '\\' => {
                    if let Some((at, n)) = chars.next() {
                        end = at + n.len_utf8();
                        word.push(n);
                    }
                }
                c => word.push(c),
            }
        }
        out.push((word, start..end));
    }
    out
}

/// A launcher wrapper in a launch option: its bytes up to the `%command%` it runs, its CLI and data folder.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct WrapperAt {
    pub span: Range<usize>,
    pub cli: String,
    pub data_dir: Option<String>,
}

/// The first launcher wrapper for Overcooked 2 in `options`: a `swofty` program, its `--data-dir`, `--game
/// overcooked_2 run --` and `%command%`.
pub fn find_wrapper(options: &str) -> Option<WrapperAt> {
    let w = words(options);
    let id = super::DEF.info.id;
    let word = |j: usize| w.get(j).map(|(s, _)| s.as_str());
    for (i, (program, span)) in w.iter().enumerate() {
        let name = program.rsplit(['/', '\\']).next().unwrap_or_default();
        if !name.eq_ignore_ascii_case("swofty") && !name.eq_ignore_ascii_case("swofty.exe") {
            continue;
        }
        let (mut j, mut data_dir, mut game) = (i + 1, None, false);
        loop {
            match word(j) {
                Some("--data-dir") => {
                    data_dir = word(j + 1).map(str::to_owned);
                    j += 2;
                }
                Some(a) if a.starts_with("--data-dir=") => {
                    data_dir = Some(a["--data-dir=".len()..].to_owned());
                    j += 1;
                }
                Some("--game") => {
                    game = word(j + 1) == Some(id);
                    j += 2;
                }
                Some(a) if a.starts_with("--game=") => {
                    game = &a["--game=".len()..] == id;
                    j += 1;
                }
                _ => break,
            }
        }
        if game && word(j) == Some("run") && word(j + 1) == Some("--") && word(j + 2) == Some(COMMAND) {
            return Some(WrapperAt {
                span: span.start..w[j + 2].1.start,
                cli: program.clone(),
                data_dir,
            });
        }
    }
    None
}

/// `options` with `wrapper` around Steam's `%command%`: what was before `%command%` stays before the wrapper and
/// what was after it stays after, and options without a `%command%` are the game's arguments, after it. A launcher
/// wrapper already there, for another CLI or data folder, is replaced.
pub fn with_wrapper(options: &str, wrapper: &Wrapper) -> String {
    let base = without_wrapper(options);
    match base.find(COMMAND) {
        Some(at) => format!("{}{} {}", &base[..at], wrapper.prefix(), &base[at..]),
        None if base.trim().is_empty() => wrapper.text(),
        None => format!("{} {}", wrapper.text(), base.trim()),
    }
}

/// `options` without any launcher wrapper for Overcooked 2; a `%command%` left on its own is no launch option.
pub fn without_wrapper(options: &str) -> String {
    let mut out = options.to_owned();
    while let Some(found) = find_wrapper(&out) {
        out.replace_range(found.span, "");
    }
    match out.trim() == COMMAND {
        true => String::new(),
        false => out,
    }
}

/// Whether the Steam users of a Steam install run a wrapper in Overcooked 2's launch options.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum OptionState {
    /// Every user's runs this launcher's wrapper.
    Set,
    /// Some user's run a wrapper, but not every user's runs this launcher's: another install or data folder.
    Other,
    /// No user's runs one.
    Unset,
}

/// Each Steam user of `steam_root` and their launch options for Overcooked 2, empty when they set none.
pub fn launch_options(steam_root: &Path) -> Vec<(String, String)> {
    let path = steam::launch_options_path("728880");
    steam::user_configs(steam_root)
        .into_iter()
        .map(|(user, file)| {
            let options = std::fs::read_to_string(&file)
                .ok()
                .and_then(|s| steam::vdf::parse(&s))
                .and_then(|v| v.path(&path).and_then(steam::vdf::Vdf::str).map(str::to_owned))
                .unwrap_or_default();
            (user, options)
        })
        .collect()
}

pub fn option_state(steam_root: &Path, wrapper: &Wrapper) -> OptionState {
    state_of(&launch_options(steam_root), wrapper)
}

pub fn state_of(options: &[(String, String)], wrapper: &Wrapper) -> OptionState {
    let found: Vec<Option<WrapperAt>> = options.iter().map(|(_, o)| find_wrapper(o)).collect();
    if !found.is_empty() && found.iter().all(|f| f.as_ref().is_some_and(|f| wrapper.is(f))) {
        OptionState::Set
    } else if found.iter().any(Option::is_some) {
        OptionState::Other
    } else {
        OptionState::Unset
    }
}

/// The Steam client, as changing a launch option needs it: Steam is closed while its config files change.
pub trait Client {
    fn running(&mut self) -> bool;
    fn shut_down(&mut self) -> Result<()>;
    /// Starts Steam and waits until it is signed in.
    fn start(&mut self, note: Note<'_>) -> Result<()>;
}

/// The Steam client of the Steam install at `steam_root` on this computer.
pub struct HereClient {
    pub steam_root: PathBuf,
}

/// How long Steam gets to close when asked.
pub const SHUTDOWN_TIMEOUT: Duration = Duration::from_secs(60);

impl Client for HereClient {
    fn running(&mut self) -> bool {
        client::status().state != client::State::Stopped
    }

    fn shut_down(&mut self) -> Result<()> {
        let starter = client::starter(&[&self.steam_root])
            .ok_or_else(|| Error::Other("Steam was not found on this computer".into()))?;
        client::shut_down(
            client::status,
            || starter.spawn(&["-shutdown"]),
            client::Wait {
                timeout: SHUTDOWN_TIMEOUT,
                poll: client::POLL_INTERVAL,
            },
        )
        .map_err(|e| Error::Other(e.to_string()))
    }

    fn start(&mut self, note: Note<'_>) -> Result<()> {
        crate::platform::Steam
            .start_client(Some(&self.steam_root), note)
            .map(|_| ())
            .map_err(Error::Other)
    }
}

/// Sets every Steam user's launch options for Overcooked 2 to what `change` makes of them: Steam is closed first
/// when it runs and started again after, signed in, even when the change failed. Nothing happens when no user's
/// options change.
pub fn change_options(
    steam_root: &Path,
    client: &mut dyn Client,
    note: Note<'_>,
    change: impl Fn(&str) -> String,
) -> Result<Vec<LaunchOptionsChange>> {
    if launch_options(steam_root).iter().all(|(_, o)| change(o) == *o) {
        return Ok(Vec::new());
    }
    let running = client.running();
    if running {
        note(ClientNote::Stage("Closing Steam…"));
        note(ClientNote::Log(
            "closing Steam: it writes its settings back when it exits, so launch options only change while it is closed"
                .into(),
        ));
        client.shut_down()?;
    }
    let changed = steam::set_launch_options(steam_root, APP_ID, change);
    if let Ok(changed) = &changed {
        for c in changed.iter().filter(|c| c.before != c.after) {
            note(ClientNote::Log(format!(
                "Overcooked 2's launch options for Steam user {}: {:?} -> {:?} (the file before is {})",
                c.user,
                c.before,
                c.after,
                c.backup.as_deref().unwrap_or(&c.file).display()
            )));
        }
    }
    if running {
        note(ClientNote::Stage("Starting Steam…"));
        client.start(note)?;
    }
    changed
}

/// Puts `wrapper` in every Steam user's launch options for Overcooked 2, as [`change_options`] does.
pub fn set_wrapper(
    steam_root: &Path,
    wrapper: &Wrapper,
    client: &mut dyn Client,
    note: Note<'_>,
) -> Result<Vec<LaunchOptionsChange>> {
    change_options(steam_root, client, note, |o| with_wrapper(o, wrapper))
}

/// Takes the launcher's wrapper out of every Steam user's launch options for Overcooked 2, as
/// [`change_options`] does; whatever else a player had there stays.
pub fn remove_wrapper(
    steam_root: &Path,
    client: &mut dyn Client,
    note: Note<'_>,
) -> Result<Vec<LaunchOptionsChange>> {
    change_options(steam_root, client, note, without_wrapper)
}

/// The launch Play left for Steam's launch option to play.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct Pending {
    /// The session file the launch plays.
    pub session: PathBuf,
    /// The core Play would have started the game with.
    pub core: PathBuf,
    /// When Play left it, in seconds since 1970.
    pub at: i64,
}

impl Pending {
    pub fn path(store: &Store) -> PathBuf {
        store.dir.join(PENDING_FILE)
    }

    pub fn write(&self, store: &Store) -> Result<()> {
        std::fs::create_dir_all(&store.dir).map_err(crate::io_err(&store.dir))?;
        crate::write_json(&Self::path(store), self)
    }

    /// The launch Play left, taken so no other start plays it: None without one, or with one older than
    /// [`PENDING_LIFE`] at `now`.
    pub fn take(store: &Store, now: i64) -> Option<Self> {
        let path = Self::path(store);
        let taken = path.with_extension(format!("taken-{}", std::process::id()));
        std::fs::rename(&path, &taken).ok()?;
        let pending: Option<Self> = crate::read_json(&taken).ok();
        std::fs::remove_file(&taken).ok();
        let life = PENDING_LIFE.as_secs() as i64;
        pending.filter(|p| p.at <= now + 5 && now - p.at <= life)
    }

    /// Takes back the launch Play left for `session`, when Steam's launch option hasn't taken it yet.
    pub fn withdraw(store: &Store, session: &Path) {
        let path = Self::path(store);
        if crate::read_json::<Self>(&path).is_ok_and(|p| p.session == session) {
            std::fs::remove_file(&path).ok();
        }
    }
}

/// The exe of Overcooked 2 in Steam's launch `command`, and the build it is.
fn game_exe(command: &[String]) -> Option<(usize, Build)> {
    command.iter().enumerate().rev().find_map(|(i, arg)| {
        let name = arg.rsplit(['/', '\\']).next().unwrap_or_default();
        if name.eq_ignore_ascii_case(LINUX_EXE) || name.eq_ignore_ascii_case(LINUX_EXE_32) {
            Some((i, Build::Linux))
        } else if name.eq_ignore_ascii_case(WINDOWS_EXE) {
            Some((
                i,
                if cfg!(windows) {
                    Build::Windows
                } else {
                    Build::Proton
                },
            ))
        } else {
            None
        }
    })
}

fn shell_join(args: &[String]) -> String {
    args.iter()
        .map(
            |a| match a.is_empty() || a.contains(|c: char| c.is_whitespace() || "\"'\\$`".contains(c)) {
                true => sh_quote(a),
                false => a.clone(),
            },
        )
        .collect::<Vec<_>>()
        .join(" ")
}

/// What Overcooked 2's Steam launch option runs for the data folder `root`: Steam's launch `command` with the core
/// put in, for the caller to exec so Steam follows the game. `env` reads the environment Steam gave. It plays the
/// launch Play left ([`Pending`]), or, when the player pressed Play in Steam, writes a session of its own. A launch
/// the core can't be put in still starts, as Steam gave it, so Steam's Play always starts the game; why is in the
/// notes, and in the session for the Play waiting on it ([`ERROR_FILE`]).
pub fn wrap(
    root: &Path,
    command: &[String],
    env: &dyn Fn(&str) -> Option<String>,
    launcher: &str,
    now: i64,
) -> Result<Exec> {
    wrap_with(root, command, env, launcher, now, &core_dir::require)
}

/// [`wrap`], with `find_core` for the core when no launch from Play names one.
pub fn wrap_with(
    root: &Path,
    command: &[String],
    env: &dyn Fn(&str) -> Option<String>,
    launcher: &str,
    now: i64,
    find_core: &dyn Fn() -> Result<CoreDir>,
) -> Result<Exec> {
    let Some(program) = command.first() else {
        return Err(Error::Other(
            "Steam gave no command; the launch option needs %command% after --".into(),
        ));
    };
    let store = Store::new(root);
    let mut notes = vec![format!("Steam's command: {}", shell_join(command))];
    let mut session_dir = None;
    let exec = match core_into(
        &store,
        command,
        env,
        launcher,
        now,
        find_core,
        &mut notes,
        &mut session_dir,
    ) {
        Ok(exec) => exec,
        Err(e) => {
            notes.push(format!("starting Overcooked 2 without Swofty Core: {e}"));
            if let Some(dir) = &session_dir {
                std::fs::write(dir.join(ERROR_FILE), e.to_string()).ok();
            }
            Exec {
                program: program.clone(),
                args: command[1..].to_vec(),
                env: Vec::new(),
                output: None,
                notes: Vec::new(),
            }
        }
    };
    notes.push(format!("running: {} {}", program, shell_join(&exec.args)));
    for (k, v) in &exec.env {
        notes.push(format!("with {k}={v}"));
    }
    let text = notes.iter().map(|n| format!("{n}\n")).collect::<String>();
    std::fs::create_dir_all(&store.dir).ok();
    std::fs::write(store.dir.join(LOG_FILE), &text).ok();
    if let Some(dir) = &session_dir {
        std::fs::write(dir.join(LOG_FILE), &text).ok();
    }
    Ok(Exec { notes, ..exec })
}

#[allow(clippy::too_many_arguments)]
fn core_into(
    store: &Store,
    command: &[String],
    env: &dyn Fn(&str) -> Option<String>,
    launcher: &str,
    now: i64,
    find_core: &dyn Fn() -> Result<CoreDir>,
    notes: &mut Vec<String>,
    session_dir: &mut Option<PathBuf>,
) -> Result<Exec> {
    notes.extend(placed::sweep_here(store).lines());
    let pending = Pending::take(store, now);
    if let Some(p) = &pending {
        *session_dir = p.session.parent().map(Path::to_path_buf);
    }
    let mut command = command.to_vec();
    let (at, build) = game_exe(&command).ok_or_else(|| {
        Error::Other(format!(
            "Steam's command names neither {LINUX_EXE} nor {WINDOWS_EXE}"
        ))
    })?;
    let exe = std::path::absolute(&command[at]).unwrap_or_else(|_| PathBuf::from(&command[at]));
    let game_dir = exe
        .parent()
        .ok_or_else(|| Error::Other(format!("{} has no folder", exe.display())))?
        .to_path_buf();
    if exe
        .file_name()
        .is_some_and(|n| n.eq_ignore_ascii_case(LINUX_EXE_32))
    {
        let wide = game_dir.join(LINUX_EXE);
        if !wide.is_file() {
            return Err(Error::Other(format!(
                "Steam started the 32-bit {LINUX_EXE_32}, which Swofty Core can't load into, and there is no {LINUX_EXE}"
            )));
        }
        notes.push(format!(
            "Steam named the 32-bit {LINUX_EXE_32}; starting {LINUX_EXE} in its place"
        ));
        command[at] = wide.display().to_string();
    }
    let (dir, core) = match pending {
        Some(pending) => {
            let dir = pending
                .session
                .parent()
                .map(Path::to_path_buf)
                .ok_or_else(|| Error::Other("Play left a launch without a session folder".into()))?;
            notes.push(format!("playing the session Play left: {}", dir.display()));
            session::reshow(&dir, build.paths())?;
            let core = match CoreDir::holds_core(&pending.core) {
                true => CoreDir(pending.core),
                false => find_core()?,
            };
            (dir, core)
        }
        None => {
            let core = find_core()?;
            let written = session::write(store, &game_dir, launcher, now, None, build.paths())?;
            notes.push(format!(
                "no launch from the launcher's Play waiting, so Steam's own Play: wrote the session {}",
                written.dir.display()
            ));
            *session_dir = Some(written.dir.clone());
            (written.dir, core)
        }
    };
    let core_launch = launch::core_launch(
        build,
        &game_dir,
        &core,
        &dir.join(session::SESSION_FILE),
        env("LD_PRELOAD").as_deref(),
        env("WINEDLLOVERRIDES").as_deref(),
    );
    if !core_launch.place.is_empty() {
        let mut record = placed::Record::new(&game_dir, build.exe(), &core_launch.place)?;
        record.pid = Some(std::process::id());
        record.write(&dir)?;
        if let Err(e) = launch::place_all(&core_launch.place) {
            std::fs::remove_file(placed::record_path(&dir)).ok();
            return Err(e);
        }
        for p in &core_launch.place {
            notes.push(format!("placed {}", p.path().display()));
        }
    }
    let mut env = core_launch.env;
    if build == Build::Linux {
        env.retain(|(k, _)| k != "LD_PRELOAD");
        command.splice(at..at, preload_step(&core));
    }
    let mut args = command[1..].to_vec();
    args.extend(core_launch.args);
    Ok(Exec {
        program: command[0].clone(),
        args,
        env,
        output: Some(dir.join(session::OUTPUT_FILE)),
        notes: Vec::new(),
    })
}

/// The step Steam's command runs the native game through: it puts Doorstop first in the `LD_PRELOAD` the game gets,
/// before Steam's own entries, such as its overlay, and becomes the game. Only the game loads Doorstop, not Steam's
/// processes between the launch option and the game, whose output Doorstop's hooks would change.
fn preload_step(core: &CoreDir) -> [String; 4] {
    [
        "/bin/sh".to_owned(),
        "-c".to_owned(),
        PRELOAD_SCRIPT.to_owned(),
        core.doorstop_linux().display().to_string(),
    ]
}

const PRELOAD_SCRIPT: &str = r#"export LD_PRELOAD="$0${LD_PRELOAD:+:$LD_PRELOAD}"; exec "$@""#;

/// Whether Steam's own program is here to ask for `-applaunch`: a `steam://` link can't give the game arguments.
fn can_applaunch(steam_root: &Path) -> bool {
    matches!(
        client::starter(&[steam_root]),
        Some(client::Starter::Exe(_) | client::Starter::Flatpak(_))
    )
}

/// How Play starts a copy.
#[derive(Debug, Clone, PartialEq)]
pub enum Route {
    /// Steam starts the copy it installed.
    Steam(GameInstall),
    /// The launcher starts the exe itself, with why it doesn't go through Steam when it would have.
    Direct(Option<String>),
}

/// How Play starts the copy in `game_dir` for the data folder `root` on `os`.
pub fn route(root: &Path, game_dir: &Path, os: Os, how: How) -> Result<Route> {
    if how.direct {
        return Ok(Route::Direct(None));
    }
    let Some(install) = steam_copy(game_dir) else {
        return Ok(Route::Direct(Some(
            "this copy of Overcooked 2 isn't one Steam installed".into(),
        )));
    };
    if !can_applaunch(&install.steam_root) {
        return Ok(Route::Direct(Some(
            "Steam's program wasn't found on this computer".into(),
        )));
    }
    if os == Os::Linux {
        if steam::user_configs(&install.steam_root).is_empty() {
            return Ok(Route::Direct(Some(
                "Steam has no signed-in user to set Overcooked 2's launch option for".into(),
            )));
        }
        let Some(cli) = crate::platform::cli::find(root) else {
            return Ok(Route::Direct(Some(format!(
                "the launcher's {} program, which Steam's launch option runs, wasn't found",
                crate::platform::cli::CLI
            ))));
        };
        if option_state(&install.steam_root, &Wrapper::new(&cli, root)) != OptionState::Set {
            return Err(Error::Other(
                "Overcooked 2's Steam launch option isn't set: press Play in the launcher once to set it, run \
                 swofty --game overcooked_2 play --set-up-steam, or start the game without Steam with --direct"
                    .into(),
            ));
        }
    }
    Ok(Route::Steam(install))
}

/// The change Play needs first for the copy in `game_dir`: on Linux, Overcooked 2's Steam launch option, when a
/// Steam copy's users don't all run this launcher's wrapper yet.
pub fn setup(root: &Path, game_dir: &Path) -> Option<Setup> {
    if Os::here() != Os::Linux {
        return None;
    }
    let install = steam_copy(game_dir)?;
    if !can_applaunch(&install.steam_root) || steam::user_configs(&install.steam_root).is_empty() {
        return None;
    }
    let cli = crate::platform::cli::find(root)?;
    (option_state(&install.steam_root, &Wrapper::new(&cli, root)) != OptionState::Set).then(|| {
        Setup::SteamLaunchOption {
            restarts: client::status().state != client::State::Stopped,
        }
    })
}

/// Sets Overcooked 2's Steam launch option for the copy in `game_dir`, as [`setup`] asks.
pub fn set_up(root: &Path, game_dir: &Path, note: Note<'_>) -> Result<()> {
    let install = steam_copy(game_dir).ok_or_else(|| {
        Error::Other(format!(
            "{} isn't a Steam copy of Overcooked 2",
            game_dir.display()
        ))
    })?;
    let cli = crate::platform::cli::find(root).ok_or_else(|| {
        Error::Other(format!(
            "the launcher's {} program wasn't found; reinstall the launcher",
            crate::platform::cli::CLI
        ))
    })?;
    let mut client = HereClient {
        steam_root: install.steam_root.clone(),
    };
    set_wrapper(&install.steam_root, &Wrapper::new(&cli, root), &mut client, note).map(|_| ())
}

/// Overcooked 2's Steam launch option as the launcher set it for the Steam that installed the copy in
/// `game_dir`, when some Steam user still has a launcher wrapper in theirs.
pub fn made_setup(game_dir: &Path) -> Option<Setup> {
    let install = steam_copy(game_dir)?;
    launch_options(&install.steam_root)
        .iter()
        .any(|(_, o)| find_wrapper(o).is_some())
        .then(|| Setup::SteamLaunchOption {
            restarts: client::status().state != client::State::Stopped,
        })
}

/// Takes the launcher's wrapper out of Overcooked 2's Steam launch option for the Steam that installed the copy
/// in `game_dir`, as [`remove_wrapper`] does.
pub fn undo_setup(game_dir: &Path, note: Note<'_>) -> Result<()> {
    let install = steam_copy(game_dir).ok_or_else(|| {
        Error::Other(format!(
            "{} isn't a Steam copy of Overcooked 2",
            game_dir.display()
        ))
    })?;
    let mut client = HereClient {
        steam_root: install.steam_root.clone(),
    };
    remove_wrapper(&install.steam_root, &mut client, note).map(|_| ())
}

/// What a start through Steam asks of the computer.
pub trait Computer {
    /// The Overcooked 2 games running now, with the exe each runs as.
    fn running(&mut self) -> Vec<(u32, &'static str)>;
    /// Brings Steam up and signed in.
    fn bring_up(&mut self, note: Note<'_>) -> Result<()>;
    /// Asks Steam to start Overcooked 2 with `args` for the game.
    fn applaunch(&mut self, args: &[String]) -> Result<()>;
    /// The game that plays the session file `session` (as the game names it, `shown`), started since `since`.
    fn find(&mut self, session: &Path, shown: &str, since: SystemTime) -> Option<(u32, &'static str)>;
    fn wait(&self) -> client::Wait {
        client::Wait {
            timeout: FIND_TIMEOUT,
            poll: client::POLL_INTERVAL,
        }
    }
}

/// This computer, with the Steam that installed the game.
pub struct Here {
    pub install: GameInstall,
    pub start_store: bool,
}

fn running_here() -> Vec<(u32, &'static str)> {
    let named = |exe: &'static str| {
        crate::platform::process::running_named(exe)
            .into_iter()
            .map(move |pid| (pid, exe))
    };
    named(LINUX_EXE).chain(named(WINDOWS_EXE)).collect()
}

impl Computer for Here {
    fn running(&mut self) -> Vec<(u32, &'static str)> {
        running_here()
    }

    fn bring_up(&mut self, note: Note<'_>) -> Result<()> {
        let ready = crate::platform::Steam
            .bring_up_for(&self.install.dir, self.start_store, note)
            .map_err(Error::Other)?;
        match ready {
            crate::platform::ClientReady::LeftClosed => Err(Error::Other(
                "Steam isn't running and starting it is turned off (Settings > Start Steam automatically); open \
                 Steam and press Play again"
                    .into(),
            )),
            _ => Ok(()),
        }
    }

    fn applaunch(&mut self, args: &[String]) -> Result<()> {
        let starter = client::starter(&[&self.install.steam_root])
            .ok_or_else(|| Error::Other("Steam was not found on this computer".into()))?;
        let mut all = vec!["-applaunch".to_owned(), APP_ID.to_string()];
        all.extend(args.iter().cloned());
        let mut child = starter
            .spawn(&all)
            .map_err(|e| Error::Other(format!("could not ask Steam to start Overcooked 2: {e}")))?;
        std::thread::spawn(move || child.wait().ok());
        Ok(())
    }

    fn find(&mut self, session: &Path, shown: &str, since: SystemTime) -> Option<(u32, &'static str)> {
        let mut by_time = None;
        for (pid, exe) in running_here() {
            if let Some(file) = crate::platform::process::env_of(pid, session::ENV) {
                if launch::Paths::read(&file) == session {
                    return Some((pid, exe));
                }
                continue;
            }
            if let Some(line) = crate::platform::process::command_line(pid) {
                if line.contains(shown) {
                    return Some((pid, exe));
                }
                continue;
            }
            let fresh = crate::platform::process::started_at(pid).is_some_and(|t| t + START_SLACK >= since);
            if fresh {
                by_time = Some((pid, exe));
            }
        }
        by_time
    }
}

/// Starts the copy in `game_dir` through Steam with `core`, for the data folder `root` on `os`: writes the
/// session, puts in what the launch needs (Doorstop's dll on Windows, the launch Play leaves for the launch option
/// on Linux), asks Steam to start the game, and follows the game Steam starts for the session.
#[allow(clippy::too_many_arguments)]
pub fn start(
    core: &CoreDir,
    root: &Path,
    game_dir: &Path,
    os: Os,
    launcher: &str,
    play_level: Option<&Path>,
    computer: &mut dyn Computer,
    note: Note<'_>,
) -> Result<Started> {
    let store = Store::new(root);
    if let Some((pid, _)) = computer.running().first() {
        return Err(Error::Other(format!(
            "Overcooked 2 is already running (pid {pid}); close it and press Play again"
        )));
    }
    for line in placed::sweep_here(&store).lines() {
        note(ClientNote::Log(line));
    }
    computer.bring_up(note)?;
    let build = match os {
        Os::Windows => Build::Windows,
        Os::Linux if launch::needs_proton(game_dir, os) => Build::Proton,
        Os::Linux => Build::Linux,
    };
    let now = crate::catalog::now_secs();
    let written = session::write(&store, game_dir, launcher, now, play_level, build.paths())?;
    let dir = written.dir.clone();
    let shown = match os {
        Os::Windows => crate::platform::disk::spaceless(&written.path),
        Os::Linux => build.paths().show(&written.path),
    }
    .display()
    .to_string();
    let mut record = None;
    let args = match os {
        Os::Windows => {
            let mut launch = launch::core_launch(build, game_dir, core, &written.path, None, None);
            for arg in launch.args.iter_mut().filter(|a| a.contains(' ')) {
                *arg = crate::platform::disk::spaceless(Path::new(arg))
                    .display()
                    .to_string();
            }
            let placed_record = placed::Record::new(game_dir, build.exe(), &launch.place)?;
            placed_record.write(&dir)?;
            if let Err(e) = launch::place_all(&launch.place) {
                std::fs::remove_file(placed::record_path(&dir)).ok();
                return Err(e);
            }
            record = Some(placed_record);
            launch.args
        }
        Os::Linux => {
            Pending {
                session: written.path.clone(),
                core: core.0.clone(),
                at: now,
            }
            .write(&store)?;
            Vec::new()
        }
    };
    let give_up = |why: Error| {
        match os {
            Os::Windows => {
                placed::take_out(&dir);
            }
            Os::Linux => Pending::withdraw(&store, &written.path),
        }
        why
    };
    note(ClientNote::Log(format!(
        "asking Steam to start Overcooked 2 for the session {}",
        dir.display()
    )));
    note(ClientNote::Stage("Waiting for Steam to start Overcooked 2…"));
    let since = SystemTime::now();
    if let Err(e) = computer.applaunch(&args) {
        return Err(give_up(e));
    }
    let wait = computer.wait();
    let asked = Instant::now();
    let (pid, exe) = loop {
        if let Ok(why) = std::fs::read_to_string(dir.join(ERROR_FILE)) {
            return Err(Error::Other(format!(
                "Steam's launch option started Overcooked 2 without Swofty Core: {}",
                why.trim()
            )));
        }
        if let Some(found) = computer.find(&written.path, &shown, since) {
            break found;
        }
        if asked.elapsed() >= wait.timeout {
            let hint = match os {
                Os::Linux => {
                    "; if Steam started it without your addons, its launch option for Overcooked 2 was changed: press \
                     Play again to set it"
                }
                Os::Windows => "",
            };
            return Err(give_up(Error::Other(format!(
                "Steam didn't start Overcooked 2 within {} s; check Steam for an update or a message waiting, then \
                 press Play again{hint}",
                wait.timeout.as_secs()
            ))));
        }
        std::thread::sleep(wait.poll);
    };
    note(ClientNote::Log(format!(
        "Steam started Overcooked 2 (pid {pid}) after {:.1} s",
        asked.elapsed().as_secs_f64()
    )));
    let record = match record {
        Some(mut record) => {
            record.pid = Some(pid);
            if let Err(e) = record.write(&dir) {
                note(ClientNote::Log(e.to_string()));
            }
            Some(record)
        }
        None => placed::Record::read(&dir),
    };
    Ok(Started {
        process: Process::Found(Followed::new(pid, exe)),
        session: dir.clone(),
        exe: game_dir.join(exe),
        placed: record
            .iter()
            .flat_map(|r| r.files.iter().map(|f| f.path.clone()))
            .collect(),
        record: record.map(|_| placed::record_path(&dir)),
    })
}
