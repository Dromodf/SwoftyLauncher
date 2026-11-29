---
title: Levels
description: The Levels tab of Swofty Launcher for Overcooked 2. Find custom levels other players uploaded, play one in the game with one click, and upload, update or delete your own with your Discord sign-in.
---

# Levels

With Overcooked 2 picked, **Levels** is the tab after **Discover**. It lists the custom levels players made in the level editor: the ones uploaded to the Swofty server, the ones you made on this computer, and the ones you downloaded.

## Finding a level

The column on the left has the search and the sections:

- **All levels**: every uploaded level, plus the levels that are only on this computer.
- **My levels**: the levels you made in the editor here, uploaded or not.
- **Downloaded**: the levels you played or downloaded from the server.

The search matches a level's name, description, author, kitchen and id. The sort is in the top right: **Newest**, **Most played**, **Most stars**, **Most downloads** or **Name A–Z**.

Each card shows the level's thumbnail, its name, who made it, the kitchen it is built on, how many players it takes, its time limit, and how often it was played and downloaded. A level you made shows **Not uploaded**, **Update to upload** or **Made by you**. A downloaded level shows **Downloaded**, or **Update ready** when the server has a newer version.

Select a card to open the level's page, with a larger thumbnail, the description and the details. **Back**, Escape or the mouse's back button returns to the list.

## Play in game

**Play in game** is on every card and on the level's page.

- When Overcooked 2 is running with Swofty Core, the launcher sends the level to the game, and the game starts it from the main menu.
- When the game isn't running, the launcher starts it with Swofty Core and the level, and the game goes straight into it. This works like **Play**: the play bar shows the game running, and **Stop** closes it.

A level from the server downloads first, to `levels/downloaded/<id>/`, then plays. A level you already downloaded plays without the server, unless the server has a newer version.

The game reports back, and the launcher shows each report:

- **Started Pass the Plates.**, or **Started Pass the Plates online: 3 players, 2 on Swofty Launcher.** for an online game.
- **Pass the Plates didn't start**, with the game's reason, for example a level made for a newer Swofty Core.
- **Saved Pass the Plates, version 2. It is under My levels.** when you save in the editor.

A level that starts from the server counts as a play for it.

## Making a level

Make a level in the game: **MODS**, then **LEVEL EDITOR**. **Open level editor**, in the header of the Levels tab, does the same: it opens the editor in the running game, or starts the game into it. On the page of a level you made, **Open in editor** opens the editor on that level.

When you save, the level shows under **My levels**.

## Uploading your levels

Uploading uses the launcher's Discord sign-in, which is the account button in the top right. Signed out, the upload button reads **Sign in to upload** and starts the sign-in.

On the page of a level you made:

- **Upload** sends a level that is only on this computer. Players see it under **All levels**.
- **Update vN to vM** sends the version you saved since your last upload. The server keeps one version per level: the newest.
- **Up to date** means the server has the version you saved. Save the level in the editor again to make a new version.
- **Delete from the server** removes your upload, after you confirm. Your copy stays under **My levels**, and players who downloaded it keep theirs.

On a downloaded level, **Remove download** deletes the copy from this computer.

The server refuses an upload when:

| Message | Why |
|---|---|
| the server already has this version of the level or a newer one | The version is not higher than the uploaded one. Save the level in the editor again. |
| another player has uploaded a level with this id | The id belongs to another player's level. |
| an admin removed this level from the server | The level can't be uploaded again. |
| the level is bigger than the levels server takes | A level upload is at most 3 MB: `level.json` at most 512 KB and `thumbnail.png` at most 2 MB. |

A level needs its `thumbnail.png`. The editor saves one with the level. If a level folder has none, save it in the editor again.

## The command line

```sh
swofty --game overcooked_2 levels list [--search <text>] [--sort new|plays|stars] [--json]
swofty --game overcooked_2 levels mine
swofty --game overcooked_2 levels download <id>
swofty --game overcooked_2 levels upload <folder or id>
swofty --game overcooked_2 levels play <id or folder> [--game-dir <folder>]
swofty --game overcooked_2 levels delete <id>
```

- `mine` lists the levels on this computer: yours first, then the downloaded ones, and any folder that can't be used, with the reason.
- `upload` and `delete` use the launcher's Discord sign-in, so sign in in the launcher first.
- `play` sends the level to the running game, or starts the game with it, and downloads it first when you give only its id.

## Where the files are

```text
$DATA/games/overcooked_2/
├── levels/
│   ├── mine/<folder>/       the levels you made: level.json and thumbnail.png
│   └── downloaded/<id>/     the levels you downloaded
└── sessions/<stamp>/
    ├── inbox/               what the launcher asks the running game to do
    └── outbox/              what the game reports back
```

`$DATA` is the launcher's data folder: see [Where your files are stored](/guide/installation#where-your-files-are-stored). **Open folder**, in the header of the Levels tab, opens `levels/`.
