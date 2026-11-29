---
title: Custom levels online
description: Swofty Core marks every player on the Invite Friends chalkboard as on Swofty Launcher or not, and loads the host's custom level for every Swofty player in an online lobby.
---

# Custom levels online

Each player on the main menu's **Invite Friends** chalkboard gets a status under their slot:

| Status | Who |
|---|---|
| green dot, **On Swofty Launcher** | you, couch players on your machine, and online players whose game runs Swofty Core |
| red dot, **Not Using Swofty Launcher**, *Things may break* | online players without Swofty Core |

A new online player shows no status for up to 3 seconds while Steam delivers their details.

When the host plays a custom level, every Swofty player in the lobby loads it too. Players without Swofty Launcher load the original kitchen, so the host gets a warning first:

```text
Custom level
Some players aren't on Swofty Launcher. Things may break.
                                   [PLAY ANYWAY]  [CANCEL]
```

**Cancel** is the default. Ask those players to start Overcooked 2 from Swofty Launcher.

## How the level travels

Swofty Core uses the Steam lobby the game already makes for online play.

1. Every Swofty player sets lobby member data `swofty` to `{"core":"<version>"}`.
2. The host puts the level's SHA-256 in lobby data `swofty.level.sha`. A level up to 4000 bytes goes in lobby data `swofty.level` too. Steam keeps about 8 KB of lobby data in all, so a bigger level goes to each Swofty guest as one reliable Steam P2P packet on channel 5.
3. Each Swofty guest checks the SHA-256 and answers in member data `swofty.ack`: the SHA-256 when it can play the level, `!<sha> <reason>` when it can't.
4. The host sends the level load once every Swofty guest has answered. Each guest applies the level before the game links the kitchen's objects, so the objects match on every machine.

A guest that can't read the level, or doesn't answer within 15 seconds, stops the start:

```text [core.log]
10:58:12 [core] custom level a1b2c3d4e5f6 refused: Sam can't load this level: unknown kind "oven"
```

The launcher gets the result in the session outbox:

```json
{"event": "level_started", "id": "a1b2c3d4e5f6", "online": true, "players": 3, "swofty_players": 3}
{"event": "level_refused", "id": "a1b2c3d4e5f6", "reason": "Two players aren't on Swofty Launcher"}
```

A level is at most 512 KB of JSON.

## Lobby in addons

```csharp [WhoIsHere.cs]
using Swofty.Overcooked2;

namespace WhoIsHere
{
    public sealed class WhoIsHere : IAddon
    {
        public void Load(AddonContext ctx)
        {
            Lobby.Changed += () =>
            {
                if (!Lobby.Online)
                {
                    ctx.Log.Info("offline");
                    return;
                }
                foreach (LobbyMember m in Lobby.Members)
                    ctx.Log.Info(m.Name + (m.IsHost ? " (host)" : "") + (m.OnSwofty ? " on Swofty " + m.CoreVersion : " not on Swofty"));
            };
        }
    }
}
```

```csharp
public static class Lobby
{
    public static bool Online { get; }
    public static bool IsHost { get; }
    public static IList<LobbyMember> Members { get; }
    public static event System.Action Changed;
}

public sealed class LobbyMember
{
    public ulong SteamId { get; }
    public string Name { get; }
    public bool IsLocal { get; }
    public bool IsHost { get; }
    public bool OnSwofty { get; }
    public string CoreVersion { get; }
}
```

- `Online`: the game is in a Steam lobby, as host or guest.
- `Members`: one entry per Steam account, yours included. Empty when offline. Couch players share their machine's entry.
- `Changed`: someone joined or left, a member's Swofty status changed, or the game went online or offline.
- `CoreVersion`: the member's Swofty Core version, or `null` when `OnSwofty` is false.
