use std::path::{Path, PathBuf};
use std::time::{Duration, SystemTime};

use super::addons::Store;
use super::core_dir::CoreDir;
use super::launch::{LINUX_EXE, Os, Paths, WINDOWS_EXE};
use super::steam::*;
use super::{placed, session};
use crate::games::{Exec, Note, Process};
use crate::platform::steam::client;
use crate::{Error, Result};

struct Tree(PathBuf);

impl Tree {
    fn new(tag: &str) -> Self {
        let dir = std::env::temp_dir().join(format!("swofty-oc2-steam-{tag}-{}", std::process::id()));
        std::fs::remove_dir_all(&dir).ok();
        std::fs::create_dir_all(&dir).unwrap();
        Self(dir)
    }

    fn file(&self, rel: &str, bytes: &[u8]) -> PathBuf {
        let path = self.0.join(rel);
        std::fs::create_dir_all(path.parent().unwrap()).unwrap();
        std::fs::write(&path, bytes).unwrap();
        path
    }

    fn core(&self) -> CoreDir {
        self.file("dist/core.json", br#"{"core":"0.1.0","std":"0.1.0"}"#);
        self.file("dist/core/Swofty.Overcooked2.Core.dll", b"MZ");
        self.file("dist/doorstop/linux_x64/libdoorstop.so", b"\x7fELF");
        self.file("dist/doorstop/windows_x86/winhttp.dll", b"MZ doorstop");
        self.file("dist/doorstop/windows_x64/winhttp.dll", b"MZ doorstop x64");
        CoreDir(self.0.join("dist"))
    }

    fn game(&self, exe: &str) -> PathBuf {
        self.file(&format!("game/{exe}"), b"\x7fELF");
        self.0.join("game")
    }

    fn data(&self) -> PathBuf {
        self.0.join("data")
    }

    fn user(&self, id: &str, text: &str) -> PathBuf {
        self.file(
            &format!("steam/userdata/{id}/config/localconfig.vdf"),
            text.as_bytes(),
        )
    }
}

impl Drop for Tree {
    fn drop(&mut self) {
        std::fs::remove_dir_all(&self.0).ok();
    }
}

fn config(options: Option<&str>) -> String {
    let app = match options {
        Some(o) => format!(
            "\t\t\t\t\t\"728880\"\n\t\t\t\t\t{{\n\t\t\t\t\t\t\"LaunchOptions\"\t\t{}\n\t\t\t\t\t}}\n",
            crate::platform::steam::vdf::quote(o)
        ),
        None => String::new(),
    };
    format!(
        "\"UserLocalConfigStore\"\n{{\n\t\"Software\"\n\t{{\n\t\t\"Valve\"\n\t\t{{\n\t\t\t\"Steam\"\n\t\t\t{{\n\t\t\t\t\"apps\"\n\t\t\t\t{{\n{app}\t\t\t\t}}\n\t\t\t}}\n\t\t}}\n\t}}\n\t\"friends\"\n\t{{\n\t\t\"PersonaName\"\t\t\"swofty\"\n\t}}\n}}\n"
    )
}

fn wrapper() -> Wrapper {
    Wrapper {
        cli: PathBuf::from("/opt/Swofty Launcher/bin/swofty"),
        data_dir: None,
    }
}

fn strings(args: &[&str]) -> Vec<String> {
    args.iter().map(|a| (*a).to_owned()).collect()
}

fn env_of(exec: &Exec) -> std::collections::BTreeMap<&str, &str> {
    exec.env.iter().map(|(k, v)| (k.as_str(), v.as_str())).collect()
}

fn no_core() -> Result<CoreDir> {
    Err(Error::Other("no core here".into()))
}

#[test]
#[cfg(unix)]
fn the_wrapper_quotes_the_cli_for_sh_and_names_the_data_folder_only_when_it_isn_t_the_default() {
    assert_eq!(
        wrapper().text(),
        "\"/opt/Swofty Launcher/bin/swofty\" --game overcooked_2 run -- %command%"
    );
    let default = Wrapper::with_default(
        Path::new("/opt/swofty"),
        Path::new("/d/default"),
        Path::new("/d/default"),
    );
    assert_eq!(default.data_dir, None);
    let other = Wrapper::with_default(
        Path::new("/opt/swofty"),
        Path::new("/d/my $data"),
        Path::new("/d/default"),
    );
    assert_eq!(
        other.text(),
        "\"/opt/swofty\" --data-dir \"/d/my \\$data\" --game overcooked_2 run -- %command%"
    );
    let found = find_wrapper(&other.text()).unwrap();
    assert_eq!(found.cli, "/opt/swofty");
    assert_eq!(found.data_dir.as_deref(), Some("/d/my $data"));
}

#[test]
fn the_wrapper_goes_around_steam_s_command_and_keeps_what_the_player_had() {
    let w = wrapper();
    let prefix = w.prefix();
    assert_eq!(with_wrapper("", &w), w.text());
    assert_eq!(with_wrapper("  ", &w), w.text());
    assert_eq!(with_wrapper("%command%", &w), format!("{prefix} %command%"));
    assert_eq!(
        with_wrapper("PROTON_LOG=1 gamemoderun %command% -screen-fullscreen 0", &w),
        format!("PROTON_LOG=1 gamemoderun {prefix} %command% -screen-fullscreen 0")
    );
    assert_eq!(
        with_wrapper("-screen-fullscreen 0", &w),
        format!("{prefix} %command% -screen-fullscreen 0")
    );
    let set = with_wrapper("mangohud %command% -x", &w);
    assert_eq!(with_wrapper(&set, &w), set);
    let moved = Wrapper {
        cli: PathBuf::from("/new/swofty"),
        data_dir: None,
    };
    assert_eq!(
        with_wrapper(&set, &moved),
        "mangohud \"/new/swofty\" --game overcooked_2 run -- %command% -x"
    );
    assert_eq!(without_wrapper(&set), "mangohud %command% -x");
    assert_eq!(without_wrapper(&w.text()), "");
    assert_eq!(without_wrapper("gamemoderun %command%"), "gamemoderun %command%");
}

#[test]
fn only_a_swofty_cli_running_overcooked_2_around_command_is_a_wrapper() {
    assert!(find_wrapper("/opt/swofty --game=overcooked_2 run -- %command%").is_some());
    assert!(find_wrapper("'/opt/a b/swofty' --data-dir=/x --game overcooked_2 run -- %command%").is_some());
    assert!(find_wrapper("C:\\\\swofty.exe --game overcooked_2 run -- %command%").is_some());
    assert!(find_wrapper("/opt/swofty run -- %command%").is_none());
    assert!(find_wrapper("/opt/swofty --game f1_25 run -- %command%").is_none());
    assert!(find_wrapper("/opt/swofty --game overcooked_2 play -- %command%").is_none());
    assert!(find_wrapper("/opt/notswofty --game overcooked_2 run -- %command%").is_none());
    assert!(find_wrapper("/opt/swofty --game overcooked_2 run -- -x").is_none());
}

#[test]
fn the_option_is_set_only_when_every_user_runs_this_launcher_s_wrapper() {
    let w = wrapper();
    let other = Wrapper {
        cli: PathBuf::from("/elsewhere/swofty"),
        data_dir: None,
    };
    let users = |a: &str, b: &str| vec![("1".to_owned(), a.to_owned()), ("2".to_owned(), b.to_owned())];
    assert_eq!(
        state_of(&users(&w.text(), &with_wrapper("-x", &w)), &w),
        OptionState::Set
    );
    assert_eq!(state_of(&users(&w.text(), ""), &w), OptionState::Other);
    assert_eq!(
        state_of(&users(&other.text(), &other.text()), &w),
        OptionState::Other
    );
    assert_eq!(state_of(&users("", "-x"), &w), OptionState::Unset);
    assert_eq!(state_of(&[], &w), OptionState::Unset);
}

#[derive(Default)]
struct FakeSteam {
    running: bool,
    calls: Vec<&'static str>,
    refuses_to_close: bool,
}

impl Client for FakeSteam {
    fn running(&mut self) -> bool {
        self.running
    }

    fn shut_down(&mut self) -> Result<()> {
        self.calls.push("shut_down");
        match self.refuses_to_close {
            true => Err(Error::Other("Steam didn't close within 60 s".into())),
            false => {
                self.running = false;
                Ok(())
            }
        }
    }

    fn start(&mut self, _: Note<'_>) -> Result<()> {
        self.calls.push("start");
        self.running = true;
        Ok(())
    }
}

#[test]
fn setting_the_wrapper_closes_steam_writes_every_user_and_starts_steam_again() {
    let t = Tree::new("set");
    let steam = t.0.join("steam");
    let one = t.user("111", &config(Some("gamemoderun %command%")));
    let two = t.user("222", &config(None));
    let before_two = std::fs::read_to_string(&two).unwrap();
    let mut client = FakeSteam {
        running: true,
        ..FakeSteam::default()
    };
    let mut stages = Vec::new();
    let changed = set_wrapper(&steam, &wrapper(), &mut client, &mut |n| {
        if let crate::platform::ClientNote::Stage(s) = n {
            stages.push(s);
        }
    })
    .unwrap();
    assert_eq!(client.calls, ["shut_down", "start"]);
    assert_eq!(stages, ["Closing Steam…", "Starting Steam…"]);
    assert_eq!(changed.len(), 2);
    assert_eq!(
        launch_options(&steam),
        [
            (
                "111".to_owned(),
                format!("gamemoderun {} %command%", wrapper().prefix())
            ),
            ("222".to_owned(), wrapper().text()),
        ]
    );
    assert_eq!(option_state(&steam, &wrapper()), OptionState::Set);
    let backup = two.with_file_name(crate::platform::steam::LOCALCONFIG_BACKUP);
    assert_eq!(std::fs::read_to_string(backup).unwrap(), before_two);
    assert!(
        std::fs::read_to_string(&one)
            .unwrap()
            .contains("\"PersonaName\"\t\t\"swofty\"")
    );

    let mut again = FakeSteam {
        running: true,
        ..FakeSteam::default()
    };
    set_wrapper(&steam, &wrapper(), &mut again, &mut |_| {}).unwrap();
    assert!(again.calls.is_empty(), "nothing to change, so Steam stays up");

    let mut closed = FakeSteam::default();
    let removed = remove_wrapper(&steam, &mut closed, &mut |_| {}).unwrap();
    assert!(closed.calls.is_empty(), "a closed Steam is only written");
    assert_eq!(removed.iter().filter(|c| c.before != c.after).count(), 2);
    assert_eq!(
        launch_options(&steam),
        [
            ("111".to_owned(), "gamemoderun %command%".to_owned()),
            ("222".to_owned(), String::new()),
        ]
    );
}

#[test]
fn a_steam_that_won_t_close_is_left_as_it_was() {
    let t = Tree::new("stuck");
    let steam = t.0.join("steam");
    let file = t.user("111", &config(None));
    let before = std::fs::read_to_string(&file).unwrap();
    let mut client = FakeSteam {
        running: true,
        refuses_to_close: true,
        ..FakeSteam::default()
    };
    let e = set_wrapper(&steam, &wrapper(), &mut client, &mut |_| {}).unwrap_err();
    assert!(e.to_string().contains("didn't close"), "{e}");
    assert_eq!(std::fs::read_to_string(&file).unwrap(), before);
}

#[test]
fn a_broken_config_still_gets_steam_started_again() {
    let t = Tree::new("broken");
    let steam = t.0.join("steam");
    t.user("111", "\"UserLocalConfigStore\"\n{\n\t\"Software\"\n");
    let mut client = FakeSteam {
        running: true,
        ..FakeSteam::default()
    };
    let e = set_wrapper(&steam, &wrapper(), &mut client, &mut |_| {}).unwrap_err();
    assert!(
        e.to_string().contains("doesn't read as a Steam config file"),
        "{e}"
    );
    assert_eq!(client.calls, ["shut_down", "start"]);
}

#[test]
fn a_launch_play_left_is_taken_once_and_only_while_it_is_fresh() {
    let t = Tree::new("pending");
    let store = Store::new(&t.data());
    let pending = Pending {
        session: t.0.join("s/session.json"),
        core: t.0.join("dist"),
        at: 1_000,
    };
    pending.write(&store).unwrap();
    assert_eq!(Pending::take(&store, 1_010), Some(pending.clone()));
    assert_eq!(Pending::take(&store, 1_010), None);
    pending.write(&store).unwrap();
    assert_eq!(
        Pending::take(&store, 1_000 + PENDING_LIFE.as_secs() as i64 + 1),
        None
    );
    assert!(!Pending::path(&store).exists());
    pending.write(&store).unwrap();
    Pending::withdraw(&store, &t.0.join("other/session.json"));
    assert!(Pending::path(&store).exists());
    Pending::withdraw(&store, &pending.session);
    assert!(!Pending::path(&store).exists());
}

fn steam_linux_command(game: &Path) -> Vec<String> {
    strings(&[
        "/steam/ubuntu12_32/reaper",
        "SteamLaunch",
        "AppId=728880",
        "--",
        "/steam/ubuntu12_32/steam-launch-wrapper",
        "--",
        &game.join(LINUX_EXE).display().to_string(),
    ])
}

fn steam_env(key: &str) -> Option<String> {
    match key {
        "LD_PRELOAD" => {
            Some("/steam/ubuntu12_32/gameoverlayrenderer.so:/steam/ubuntu12_64/gameoverlayrenderer.so".into())
        }
        "WINEDLLOVERRIDES" => Some("steam.exe=b".into()),
        _ => None,
    }
}

#[test]
fn steam_s_own_play_gets_a_session_of_its_own_with_doorstop_put_in_just_before_the_game() {
    let t = Tree::new("wrap-linux");
    let core = t.core();
    let game = t.game(LINUX_EXE);
    let command = steam_linux_command(&game);
    let find = || Ok(core.clone());
    let exec = wrap_with(&t.data(), &command, &steam_env, "1.10.75", 1_000, &find).unwrap();
    assert_eq!(exec.program, command[0]);
    let dir = session::next_dir(&Store::new(&t.data()), 1_000)
        .parent()
        .unwrap()
        .read_dir()
        .unwrap()
        .flatten()
        .map(|e| e.path())
        .next()
        .unwrap();
    let file = dir.join(session::SESSION_FILE);
    assert!(file.is_file());
    let mut want = command[1..6].to_vec();
    want.extend(strings(&["/bin/sh", "-c"]));
    want.push(exec.args[7].clone());
    want.push(core.doorstop_linux().display().to_string());
    want.push(command[6].clone());
    want.extend(strings(&[
        "-logFile",
        &dir.join(session::GAME_LOG_FILE).display().to_string(),
        super::launch::SESSION_ARG,
        &file.display().to_string(),
    ]));
    assert_eq!(exec.args, want);
    let env = env_of(&exec);
    assert_eq!(env["SWOFTY_OC2_SESSION"], file.display().to_string());
    assert_eq!(env["DOORSTOP_ENABLED"], "1");
    assert_eq!(
        env["DOORSTOP_TARGET_ASSEMBLY"],
        core.target_assembly().display().to_string()
    );
    assert!(
        !env.contains_key("LD_PRELOAD"),
        "Steam's processes before the game keep Steam's own"
    );
    assert!(!env.contains_key("WINEDLLOVERRIDES"));
    assert_eq!(exec.output, Some(dir.join(session::OUTPUT_FILE)));
    let log = std::fs::read_to_string(t.data().join("games/overcooked_2").join(LOG_FILE)).unwrap();
    assert!(log.contains("Steam's own Play"), "{log}");
    assert!(dir.join(LOG_FILE).is_file());
    assert!(!game.join("winhttp.dll").exists());
}

#[test]
#[cfg(unix)]
fn the_step_before_the_game_puts_doorstop_before_steam_s_preloads_and_becomes_the_game() {
    let t = Tree::new("wrap-step");
    let core = t.core();
    let game = t.game(LINUX_EXE);
    let find = || Ok(core.clone());
    let exec = wrap_with(
        &t.data(),
        &steam_linux_command(&game),
        &steam_env,
        "1.10.75",
        1_000,
        &find,
    )
    .unwrap();
    let at = exec.args.iter().position(|a| a == "/bin/sh").unwrap();
    let step = &exec.args[at..at + 4];
    let printed = |preload: Option<&str>| {
        let mut cmd = std::process::Command::new(&step[0]);
        cmd.args(&step[1..])
            .args(["/bin/sh", "-c", "printf %s \"$LD_PRELOAD\"; exit 3"]);
        match preload {
            Some(p) => cmd.env("LD_PRELOAD", p),
            None => cmd.env_remove("LD_PRELOAD"),
        };
        let out = cmd.output().unwrap();
        assert_eq!(
            out.status.code(),
            Some(3),
            "the step becomes the game and keeps its exit code"
        );
        String::from_utf8(out.stdout).unwrap()
    };
    let doorstop = core.doorstop_linux().display().to_string();
    assert_eq!(printed(None), doorstop);
    assert_eq!(
        printed(Some("/steam/overlay.so")),
        format!("{doorstop}:/steam/overlay.so")
    );
}

#[test]
#[cfg(not(windows))]
fn the_launch_play_left_is_played_under_proton_with_its_paths_shown_through_wine() {
    let t = Tree::new("wrap-proton");
    let core = t.core();
    let game = t.game(WINDOWS_EXE);
    let store = Store::new(&t.data());
    let written = session::write(&store, &game, "1.10.75", 1_000, None, Paths::Host).unwrap();
    Pending {
        session: written.path.clone(),
        core: core.0.clone(),
        at: 1_000,
    }
    .write(&store)
    .unwrap();
    let command = strings(&[
        "/steam/ubuntu12_32/reaper",
        "SteamLaunch",
        "AppId=728880",
        "--",
        "/steam/ubuntu12_32/steam-launch-wrapper",
        "--",
        "/steam/steamapps/common/SteamLinuxRuntime_sniper/_v2-entry-point",
        "--verb=waitforexitandrun",
        "--",
        "/steam/steamapps/common/Proton 10.0/proton",
        "waitforexitandrun",
        &game.join(WINDOWS_EXE).display().to_string(),
    ]);
    let exec = wrap_with(&t.data(), &command, &steam_env, "1.10.75", 1_010, &no_core).unwrap();
    assert!(!Pending::path(&store).exists());
    let wine = |p: &Path| Paths::Wine.show(p).display().to_string();
    let mut want = command[1..].to_vec();
    want.extend([
        "-logFile".to_owned(),
        wine(&written.dir.join(session::GAME_LOG_FILE)),
        super::launch::SESSION_ARG.to_owned(),
        wine(&written.path),
        "--doorstop-enabled".to_owned(),
        "true".to_owned(),
        "--doorstop-target-assembly".to_owned(),
        wine(&core.target_assembly()),
    ]);
    assert_eq!(exec.args, want);
    let env = env_of(&exec);
    assert_eq!(env["SWOFTY_OC2_SESSION"], wine(&written.path));
    assert_eq!(env["WINEDLLOVERRIDES"], "steam.exe=b;winhttp=n,b");
    assert!(!env.contains_key("LD_PRELOAD"));
    assert_eq!(session::paths_of(&written.dir), Paths::Wine);
    let record = placed::Record::read(&written.dir).unwrap();
    assert_eq!(record.pid, Some(std::process::id()));
    assert_eq!(record.files.len(), 1);
    assert_eq!(std::fs::read(game.join("winhttp.dll")).unwrap(), b"MZ doorstop");
    assert!(placed::take_out(&written.dir).is_empty());
    assert!(!game.join("winhttp.dll").exists());
}

#[test]
fn without_its_core_the_game_still_starts_as_steam_gave_it_and_play_hears_why() {
    let t = Tree::new("wrap-nocore");
    let game = t.game(LINUX_EXE);
    let store = Store::new(&t.data());
    let written = session::write(&store, &game, "1.10.75", 1_000, None, Paths::Host).unwrap();
    Pending {
        session: written.path.clone(),
        core: t.0.join("gone"),
        at: 1_000,
    }
    .write(&store)
    .unwrap();
    let command = steam_linux_command(&game);
    let exec = wrap_with(&t.data(), &command, &steam_env, "1.10.75", 1_001, &no_core).unwrap();
    assert_eq!(exec.program, command[0]);
    assert_eq!(exec.args, command[1..]);
    assert!(exec.env.is_empty());
    assert!(
        exec.notes
            .iter()
            .any(|n| n.contains("without Swofty Core: no core here"))
    );
    let why = std::fs::read_to_string(written.dir.join(ERROR_FILE)).unwrap();
    assert_eq!(why, "no core here");

    let game_32 = t.game("Overcooked2.x86");
    let mut command_32 = steam_linux_command(&game_32);
    *command_32.last_mut().unwrap() = game_32.join("Overcooked2.x86").display().to_string();
    let core = t.core();
    let find = || Ok(core.clone());
    let exec = wrap_with(&t.data(), &command_32, &steam_env, "1.10.75", 1_001, &find).unwrap();
    assert_eq!(exec.args[9], game.join(LINUX_EXE).display().to_string());
    assert!(env_of(&exec).contains_key("DOORSTOP_ENABLED"));

    let odd = strings(&["/bin/true", "-x"]);
    let exec = wrap_with(&t.data(), &odd, &steam_env, "1.10.75", 1_001, &no_core).unwrap();
    assert_eq!(
        (exec.program.as_str(), exec.args.as_slice()),
        ("/bin/true", &odd[1..])
    );
    assert!(wrap_with(&t.data(), &[], &steam_env, "1.10.75", 1_001, &no_core).is_err());
}

struct FakeComputer {
    os: Os,
    root: PathBuf,
    game: PathBuf,
    running: Vec<(u32, &'static str)>,
    steam_starts: bool,
    asked: Vec<Vec<String>>,
    exec: Option<Exec>,
}

impl FakeComputer {
    fn new(os: Os, t: &Tree, game: &Path) -> Self {
        Self {
            os,
            root: t.data(),
            game: game.to_path_buf(),
            running: Vec::new(),
            steam_starts: true,
            asked: Vec::new(),
            exec: None,
        }
    }
}

impl Computer for FakeComputer {
    fn running(&mut self) -> Vec<(u32, &'static str)> {
        self.running.clone()
    }

    fn bring_up(&mut self, _: Note<'_>) -> Result<()> {
        Ok(())
    }

    fn applaunch(&mut self, args: &[String]) -> Result<()> {
        self.asked.push(args.to_vec());
        if self.steam_starts && self.os == Os::Linux {
            let command = steam_linux_command(&self.game);
            self.exec = Some(wrap_with(
                &self.root,
                &command,
                &steam_env,
                "1.10.75",
                crate::catalog::now_secs(),
                &no_core,
            )?);
        }
        Ok(())
    }

    fn find(&mut self, session: &Path, shown: &str, _: SystemTime) -> Option<(u32, &'static str)> {
        if !self.steam_starts {
            return None;
        }
        match self.os {
            Os::Linux => {
                let exec = self.exec.as_ref()?;
                (env_of(exec).get("SWOFTY_OC2_SESSION") == Some(&session.display().to_string().as_str()))
                    .then_some((4242, LINUX_EXE))
            }
            Os::Windows => self
                .asked
                .last()?
                .iter()
                .any(|a| a == shown)
                .then_some((7777, WINDOWS_EXE)),
        }
    }

    fn wait(&self) -> client::Wait {
        client::Wait {
            timeout: Duration::from_millis(300),
            poll: Duration::from_millis(10),
        }
    }
}

#[test]
fn on_windows_steam_is_asked_for_the_core_s_arguments_and_the_game_it_starts_is_followed() {
    let t = Tree::new("start-windows");
    let core = t.core();
    let game = t.game(WINDOWS_EXE);
    let mut pc = FakeComputer::new(Os::Windows, &t, &game);
    let started = start(
        &core,
        &t.data(),
        &game,
        Os::Windows,
        "1.10.75",
        None,
        &mut pc,
        &mut |_| {},
    )
    .unwrap();
    let file = started.session.join(session::SESSION_FILE);
    assert_eq!(
        pc.asked,
        [strings(&[
            "-logFile",
            &started.session.join(session::GAME_LOG_FILE).display().to_string(),
            super::launch::SESSION_ARG,
            &file.display().to_string(),
            "--doorstop-enabled",
            "true",
            "--doorstop-target-assembly",
            &core.target_assembly().display().to_string(),
        ])]
    );
    assert!(matches!(&started.process, Process::Found(f) if f.pid == 7777));
    assert_eq!(started.exe, game.join(WINDOWS_EXE));
    assert_eq!(started.placed, [game.join("winhttp.dll")]);
    assert_eq!(placed::Record::read(&started.session).unwrap().pid, Some(7777));
    assert!(game.join("winhttp.dll").is_file());
    assert!(!Pending::path(&Store::new(&t.data())).exists());
    started.finish();
    assert!(!game.join("winhttp.dll").exists());
}

#[test]
fn on_linux_steam_s_launch_option_plays_the_session_play_left() {
    let t = Tree::new("start-linux");
    let core = t.core();
    let game = t.game(LINUX_EXE);
    let mut pc = FakeComputer::new(Os::Linux, &t, &game);
    let started = start(
        &core,
        &t.data(),
        &game,
        Os::Linux,
        "1.10.75",
        None,
        &mut pc,
        &mut |_| {},
    )
    .unwrap();
    assert_eq!(pc.asked, [Vec::<String>::new()]);
    assert!(matches!(&started.process, Process::Found(f) if f.pid == 4242));
    let exec = pc.exec.unwrap();
    assert_eq!(
        env_of(&exec)["SWOFTY_OC2_SESSION"],
        started.session.join(session::SESSION_FILE).display().to_string()
    );
    assert_eq!(
        env_of(&exec)["DOORSTOP_TARGET_ASSEMBLY"],
        core.target_assembly().display().to_string()
    );
    assert!(started.placed.is_empty());
    assert!(!Pending::path(&Store::new(&t.data())).exists());
}

#[test]
fn a_game_steam_never_starts_gives_up_in_time_and_takes_back_what_play_left() {
    let t = Tree::new("start-timeout");
    let core = t.core();
    for os in [Os::Windows, Os::Linux] {
        let game = t.game(if os == Os::Windows { WINDOWS_EXE } else { LINUX_EXE });
        let mut pc = FakeComputer::new(os, &t, &game);
        pc.steam_starts = false;
        let e = start(&core, &t.data(), &game, os, "1.10.75", None, &mut pc, &mut |_| {}).unwrap_err();
        assert!(
            e.to_string()
                .starts_with("Steam didn't start Overcooked 2 within 0 s"),
            "{e}"
        );
        assert!(!game.join("winhttp.dll").exists());
        assert!(!Pending::path(&Store::new(&t.data())).exists());
    }
}

#[test]
fn a_running_game_or_a_launch_option_that_failed_stops_play() {
    let t = Tree::new("start-refused");
    let core = t.core();
    let game = t.game(LINUX_EXE);
    let mut pc = FakeComputer::new(Os::Linux, &t, &game);
    pc.running = vec![(99, LINUX_EXE)];
    let e = start(
        &core,
        &t.data(),
        &game,
        Os::Linux,
        "1.10.75",
        None,
        &mut pc,
        &mut |_| {},
    )
    .unwrap_err();
    assert!(e.to_string().contains("already running (pid 99)"), "{e}");
    assert!(pc.asked.is_empty());

    let mut pc = FakeComputer::new(Os::Linux, &t, &game);
    pc.steam_starts = true;
    let pending_core = t.0.join("dist");
    std::fs::rename(&pending_core, t.0.join("dist-gone")).unwrap();
    let e = start(
        &core,
        &t.data(),
        &game,
        Os::Linux,
        "1.10.75",
        None,
        &mut pc,
        &mut |_| {},
    )
    .unwrap_err();
    assert!(
        e.to_string()
            .contains("launch option started Overcooked 2 without Swofty Core: no core here"),
        "{e}"
    );
}
