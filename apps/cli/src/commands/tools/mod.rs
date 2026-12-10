//! Installing, publishing and running standalone desktop Tools.

mod broker;
mod jobs;

use std::path::PathBuf;
use std::process::ExitCode;

use anyhow::{Context, Result, anyhow};
use clap::Subcommand;
use swofty_core::tools::{Tools, catalog};

use super::{Execute, Invocation};

#[derive(Subcommand)]
pub(crate) enum ToolsCommand {
    /// List installed Tools.
    List,
    /// Read the standalone Tool catalog.
    Browse,
    /// Install a local .swoftytool package. Reinstalls and updates use the same command.
    Install { package: PathBuf },
    /// Install or update a Tool from the catalog.
    Get { id: String },
    /// Remove the installed program, keeping its workspace and exported content.
    Remove { id: String },
    /// Run the Tool with a local Swofty IPC session.
    Run {
        id: String,
        /// Grant the IPC game permissions the Tool declares for this opening.
        #[arg(long)]
        allow_game_access: bool,
        /// Use the selected F1 25 copy rather than the configured default.
        #[arg(long)]
        game_dir: Option<PathBuf>,
    },
    /// Print the manifest of a package without installing it.
    Inspect { package: PathBuf },
    /// Print a catalog entry for a package already uploaded to an HTTPS release.
    Listing { package: PathBuf, url: String },
}

impl Execute for ToolsCommand {
    fn execute(self, invocation: &Invocation) -> Result<ExitCode> {
        let tools = Tools::new(&invocation.store.root);
        match self {
            Self::List => print_json(
                tools
                    .list()?
                    .into_iter()
                    .map(|item| item.manifest)
                    .collect::<Vec<_>>(),
            )?,
            Self::Browse => print_json(catalog::Catalog::fetch()?)?,
            Self::Install { package } => print_json(tools.install(&package)?.manifest)?,
            Self::Get { id } => {
                let catalog = catalog::Catalog::fetch()?;
                let item = catalog
                    .tools
                    .iter()
                    .find(|item| item.id == id)
                    .with_context(|| format!("Tool {id} is missing from the catalog"))?;
                print_json(tools.install_release(item)?.manifest)?;
            }
            Self::Remove { id } => tools.remove(&id)?,
            Self::Run {
                id,
                allow_game_access,
                game_dir,
            } => {
                return broker::run(invocation, &tools, &id, allow_game_access, game_dir);
            }
            Self::Inspect { package } => print_json(Tools::inspect(&package)?)?,
            Self::Listing { package, url } => print_json(catalog::Listing::from_file(&package, url)?)?,
        }
        Ok(ExitCode::SUCCESS)
    }
}

fn print_json(value: impl serde::Serialize) -> Result<()> {
    println!("{}", serde_json::to_string_pretty(&value)?);
    Ok(())
}

fn failure(kind: &str, message: impl std::fmt::Display) -> anyhow::Error {
    anyhow!("{kind}: {message}")
}
