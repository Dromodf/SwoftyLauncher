//! `swofty --game overcooked_2 levels ...`: the custom levels players uploaded, the ones made in the editor here,
//! and Play in game.

use std::path::{Path, PathBuf};
use std::process::ExitCode;

use anyhow::{Context, Result, bail};
use clap::Subcommand;
use swofty_core::games::overcooked_2::inbox::{self, Command};
use swofty_core::games::overcooked_2::levels::api::{Client, Level, Sort};
use swofty_core::games::overcooked_2::levels::{self, Local, Origin, Store, package};

use crate::commands::{Execute, Invocation};

#[derive(Subcommand)]
pub(crate) enum LevelsCommand {
    #[command(about = "List the levels players uploaded")]
    List {
        #[arg(long, help = "Only the levels whose name, description or author has this")]
        search: Option<String>,
        #[arg(long, value_parser = parse_sort, help = "new, plays or stars")]
        sort: Option<Sort>,
        #[arg(long, help = "Print the server's answer as JSON")]
        json: bool,
    },
    #[command(about = "List the levels made in the editor on this computer, then the downloaded ones")]
    Mine,
    #[command(about = "Download a level from the server into levels/downloaded/<id>")]
    Download { id: String },
    #[command(
        about = "Upload a level folder (or the id of a level made here) with the launcher's Discord sign-in"
    )]
    Upload { level: String },
    #[command(
        about = "Play a level (an id or a folder) in the running game, or start the game with it; downloads it first when needed"
    )]
    Play {
        level: String,
        #[arg(
            long,
            help = "Game folder (default: the copy the launcher plays, else the first one found)"
        )]
        game_dir: Option<PathBuf>,
    },
    #[command(about = "Delete a level you uploaded from the server")]
    Delete { id: String },
}

fn parse_sort(s: &str) -> Result<Sort, String> {
    Sort::parse(s).ok_or_else(|| format!("{s} is not a sort: new, plays or stars"))
}

impl Execute for LevelsCommand {
    fn execute(self, invocation: &Invocation) -> Result<ExitCode> {
        let game = invocation.game;
        if !game.caps().levels {
            bail!(
                "{} has no custom levels; levels are for Overcooked 2: swofty --game overcooked_2 levels",
                game.info.name
            );
        }
        let root = &invocation.store.root;
        let store = Store::new(root);
        let client = Client::here(root);
        match self {
            Self::List { search, sort, json } => {
                let levels = client.list(search.as_deref(), sort)?;
                match json {
                    true => println!("{}", serde_json::to_string_pretty(&levels)?),
                    false => print!("{}", list(&levels, &client.base)),
                }
            }
            Self::Mine => print!("{}", mine(&store)),
            Self::Download { id } => {
                let local = download(&client, &store, &id)?;
                println!(
                    "downloaded {} v{} to {}",
                    local.id(),
                    local.envelope.version,
                    local.dir.display()
                );
            }
            Self::Upload { level } => {
                if !client.signed_in() {
                    bail!(
                        "sign in with Discord in Swofty Launcher first (the account button in the top right); levels upload with that sign-in"
                    );
                }
                let dir = level_dir(&store, &level)
                    .with_context(|| format!("{level} is not a level folder or a level made here"))?;
                let (envelope, zip) = package::pack(&dir)?;
                let uploaded = client.upload(&zip)?;
                println!(
                    "uploaded {} v{} {} ({} bytes)",
                    uploaded.id(),
                    uploaded.envelope.version,
                    envelope.name,
                    zip.len()
                );
            }
            Self::Play { level, game_dir } => play(invocation, &client, &store, &level, game_dir)?,
            Self::Delete { id } => {
                client.delete(&id)?;
                println!("deleted {id} from {}", client.base);
            }
        }
        Ok(ExitCode::SUCCESS)
    }
}

fn list(levels: &[Level], base: &str) -> String {
    if levels.is_empty() {
        return format!("no levels uploaded to {base} yet\n");
    }
    let mut out = format!(
        "{:12} {:>4} {:>6} {:>9}  {}\n",
        "id", "ver", "plays", "downloads", "name"
    );
    for l in levels {
        let e = &l.envelope;
        out.push_str(&format!(
            "{:12} {:>4} {:>6} {:>9}  {} by {} ({}, {}-{} players)\n",
            e.id,
            e.version,
            l.plays,
            l.downloads,
            e.name,
            l.author(),
            e.kitchen(),
            e.players.min,
            e.players.max
        ));
    }
    out
}

fn mine(store: &Store) -> String {
    let (local, unreadable) = store.read();
    let mut out = String::new();
    if local.is_empty() && unreadable.is_empty() {
        out.push_str(&format!(
            "no levels in {}; make one in the game: MODS > LEVEL EDITOR\n",
            store.dir.display()
        ));
    }
    for l in &local {
        let e = &l.envelope;
        let origin = match l.origin {
            Origin::Mine => "mine",
            Origin::Downloaded => "downloaded",
        };
        out.push_str(&format!(
            "{:12} v{:<4} {origin:10} {} ({}, {}-{} players)  {}\n",
            e.id,
            e.version,
            e.name,
            e.kitchen(),
            e.players.min,
            e.players.max,
            l.dir.display()
        ));
    }
    for u in &unreadable {
        out.push_str(&format!("{:12} {:5} {:10} {}\n", u.id, "?", "unusable", u.reason));
    }
    out
}

/// The level folder `level` names: a folder, or the id of a level on this computer.
fn level_dir(store: &Store, level: &str) -> Option<PathBuf> {
    let path = Path::new(level);
    if path.join(levels::LEVEL_FILE).is_file() {
        return Some(path.to_path_buf());
    }
    store.find(level).map(|l| l.dir)
}

fn download(client: &Client, store: &Store, id: &str) -> Result<Local> {
    if !levels::valid_id(id) {
        bail!("{id:?} is not a level id: 12 lowercase hex characters");
    }
    let level = client.get(id)?;
    let zip = client.download(&level)?;
    Ok(store.install(&zip, Some(id))?)
}

fn play(
    invocation: &Invocation,
    client: &Client,
    store: &Store,
    level: &str,
    game_dir: Option<PathBuf>,
) -> Result<()> {
    let game = invocation.game;
    let root = &invocation.store.root;
    let dir = match level_dir(store, level) {
        Some(dir) => dir,
        None if levels::valid_id(level) => download(client, store, level)?.dir,
        None => bail!("{level} is not a level folder or a level id"),
    };
    let envelope = levels::read(&dir)?;
    let dir = std::path::absolute(&dir).unwrap_or(dir);
    let launch = game.launch.context("this game has no Play")?;
    if let Some(session) = launch.running_session(root) {
        let sent = inbox::send(&session, &Command::PlayLevel { dir: dir.clone() })?;
        println!("sent {} to the running game ({})", envelope.name, sent.display());
        return Ok(());
    }
    let copy = match game_dir {
        Some(dir) => dir,
        None => crate::commands::play::copy(invocation, game)?,
    };
    let started = launch
        .start_level(root, &copy, &dir)
        .with_context(|| format!("starting {} with {}", game.info.name, envelope.name))?;
    println!(
        "started {} (pid {}) to play {}",
        game.info.name,
        started.game_pid(),
        envelope.name
    );
    println!("session {}", started.session.display());
    Ok(())
}
