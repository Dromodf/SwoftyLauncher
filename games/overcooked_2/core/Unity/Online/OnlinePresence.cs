using System;
using System.Collections.Generic;
using System.Reflection;
using HarmonyLib;
using UnityEngine;

namespace Swofty.Overcooked2.Core
{
    internal enum SlotStatus
    {
        None,
        Unknown,
        OnSwofty,
        NotOnSwofty,
    }

    internal sealed class MemberInfo
    {
        internal ulong SteamId;
        internal string Name;
        internal bool IsLocal;
        internal bool IsHost;
        internal string Core;
        internal string Ack;
        internal float Since;
        internal bool Fake;
    }

    internal static class OnlinePresence
    {
        private const float Interval = 0.25f;
        private const float UnknownGrace = 3f;
        private const ulong FakeIdBase = 0x0110000100000000UL;

        private static CoreHost host;
        private static FieldInfo coordinatorField;
        private static FieldInfo lobbyIdField;
        private static float nextTick;
        private static ulong lobby;
        private static ulong localId;
        private static bool isHost;
        private static string presence;
        private static readonly Dictionary<ulong, string> names = new Dictionary<ulong, string>();
        private static readonly Dictionary<ulong, float> firstSeen = new Dictionary<ulong, float>();
        private static List<MemberInfo> members = new List<MemberInfo>();
        private static List<FakeMember> fakes = new List<FakeMember>();
        private static bool warned;
        private static float presenceSetAt = float.MinValue;
        private static int presenceSets;

        internal static ulong LobbyId
        {
            get { return lobby; }
        }

        internal static bool IsHost
        {
            get { return lobby != 0 && isHost; }
        }

        internal static List<MemberInfo> Members
        {
            get { return new List<MemberInfo>(members); }
        }

        internal static List<FakeMember> Fakes
        {
            get { return fakes; }
        }

        internal static void Install(Harmony harmony, CoreHost coreHost)
        {
            host = coreHost;
            presence = LevelShare.PresenceValue(Runtime.CoreVersion);
            Type status = AccessTools.TypeByName("ConnectionStatus");
            coordinatorField = status == null ? null : AccessTools.Field(status, "m_iOnlineMultiplayerSessionCoordinator");
            Type steamCoordinator = AccessTools.TypeByName("Team17.Online.SteamOnlineMultiplayerSessionCoordinator");
            lobbyIdField = steamCoordinator == null ? null : AccessTools.Field(steamCoordinator, "m_lobbyId");
            if (coordinatorField == null || lobbyIdField == null || !Steam.Resolve(lobbyIdField.FieldType))
            {
                coordinatorField = null;
                host.Log.Warn("no Steam lobby access; Swofty presence is off");
            }
            fakes = FakeMembers.Parse(Environment.GetEnvironmentVariable(FakeMembers.Variable));
            if (fakes.Count > 0)
            {
                host.Log.Warn(FakeMembers.Variable + " is set: showing " + fakes.Count + " fake lobby member(s); debug only");
            }
            Chalkboard.Install(harmony, host);
            OnlineLevels.Install(harmony, host);
            Publish();
        }

        internal static void Tick()
        {
            float now = Time.realtimeSinceStartup;
            if (now < nextTick)
            {
                return;
            }
            nextTick = now + Interval;
            try
            {
                Refresh(now);
            }
            catch (Exception e)
            {
                if (!warned)
                {
                    warned = true;
                    host.Log.Warn("lobby presence failed: " + Events.Describe(e));
                }
            }
            OnlineLevels.Tick(now);
            Chalkboard.RefreshAll();
        }

        private static ulong CurrentLobby()
        {
            if (coordinatorField == null || lobbyIdField == null || !Steam.Ready)
            {
                return 0;
            }
            object coordinator = coordinatorField.GetValue(null);
            if (coordinator == null || !lobbyIdField.DeclaringType.IsInstanceOfType(coordinator))
            {
                return 0;
            }
            return Steam.Value(lobbyIdField.GetValue(coordinator));
        }

        private static void Refresh(float now)
        {
            ulong current = CurrentLobby();
            if (current != lobby)
            {
                if (current == 0)
                {
                    host.Log.Info("left the Steam lobby");
                }
                lobby = current;
                firstSeen.Clear();
                presenceSetAt = float.MinValue;
                presenceSets = 0;
                if (current != 0)
                {
                    localId = Steam.LocalId();
                    host.Log.Info("in Steam lobby " + current + (Steam.Owner(current) == localId ? " as host" : ""));
                }
            }
            List<MemberInfo> now2 = new List<MemberInfo>();
            if (lobby != 0)
            {
                if (now - presenceSetAt > 5f && Steam.MemberData(lobby, localId, LevelShare.PresenceKey) != presence)
                {
                    Steam.SetMemberData(lobby, LevelShare.PresenceKey, presence);
                    presenceSetAt = now;
                    if (presenceSets++ < 3)
                    {
                        host.Log.Info("set lobby member data " + LevelShare.PresenceKey + " = " + presence);
                    }
                }
                ulong owner = Steam.Owner(lobby);
                isHost = owner == localId;
                foreach (ulong id in Steam.Members(lobby))
                {
                    MemberInfo m = new MemberInfo();
                    m.SteamId = id;
                    m.IsLocal = id == localId;
                    m.IsHost = id == owner;
                    m.Name = NameOf(id, m.IsLocal);
                    m.Core = m.IsLocal ? Runtime.CoreVersion : LevelShare.PresenceCore(Steam.MemberData(lobby, id, LevelShare.PresenceKey));
                    m.Ack = m.IsLocal ? null : Steam.MemberData(lobby, id, LevelShare.AckKey);
                    float seen;
                    if (!firstSeen.TryGetValue(id, out seen))
                    {
                        seen = now;
                        firstSeen[id] = now;
                    }
                    m.Since = seen;
                    now2.Add(m);
                }
            }
            else
            {
                isHost = false;
            }
            for (int i = 0; i < fakes.Count; i++)
            {
                MemberInfo f = new MemberInfo();
                f.SteamId = FakeIdBase + (ulong)(i + 1);
                f.Name = fakes[i].Name;
                f.Core = fakes[i].OnSwofty ? Runtime.CoreVersion : null;
                f.Since = -UnknownGrace;
                f.Fake = true;
                now2.Add(f);
            }
            members = now2;
            Publish();
        }

        private static void Publish()
        {
            List<LobbyMember> list = new List<LobbyMember>();
            foreach (MemberInfo m in members)
            {
                list.Add(new LobbyMember(m.SteamId, m.Name, m.IsLocal, m.IsHost, m.Core));
            }
            Lobby.Set(lobby != 0 || fakes.Count > 0, IsHost, list);
        }

        private static string NameOf(ulong id, bool local)
        {
            string name;
            if (names.TryGetValue(id, out name) && name.Length > 0)
            {
                return name;
            }
            name = Steam.Name(id, local);
            names[id] = name;
            return name;
        }

        internal static MemberInfo Find(ulong steamId)
        {
            foreach (MemberInfo m in members)
            {
                if (m.SteamId == steamId)
                {
                    return m;
                }
            }
            return null;
        }

        internal static SlotStatus StatusOf(MemberInfo m)
        {
            if (m == null)
            {
                return SlotStatus.Unknown;
            }
            if (m.IsLocal || m.Core != null)
            {
                return SlotStatus.OnSwofty;
            }
            return Time.realtimeSinceStartup - m.Since < UnknownGrace ? SlotStatus.Unknown : SlotStatus.NotOnSwofty;
        }

        internal static List<GateMember> GateMembers()
        {
            List<GateMember> list = new List<GateMember>();
            foreach (MemberInfo m in members)
            {
                if (m.Fake && lobby != 0)
                {
                    continue;
                }
                GateMember g = new GateMember();
                g.Name = string.IsNullOrEmpty(m.Name) ? "A player" : m.Name;
                g.IsLocal = m.IsLocal;
                g.OnSwofty = m.IsLocal || m.Core != null;
                g.Ack = m.Ack;
                list.Add(g);
            }
            return list;
        }

        internal static void SetAck(string value)
        {
            if (lobby == 0)
            {
                return;
            }
            if (Steam.MemberData(lobby, localId, LevelShare.AckKey) != (value ?? string.Empty))
            {
                Steam.SetMemberData(lobby, LevelShare.AckKey, value ?? string.Empty);
            }
        }
    }
}
