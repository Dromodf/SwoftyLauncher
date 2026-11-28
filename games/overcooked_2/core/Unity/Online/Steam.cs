using System;
using System.Collections.Generic;
using System.Reflection;
using HarmonyLib;

namespace Swofty.Overcooked2.Core
{
    internal static class Steam
    {
        private static Type steamIdType;
        private static ConstructorInfo steamIdCtor;
        private static FieldInfo steamIdValue;
        private static MethodInfo getNumMembers;
        private static MethodInfo getMemberByIndex;
        private static MethodInfo getMemberData;
        private static MethodInfo setMemberData;
        private static MethodInfo getLobbyData;
        private static MethodInfo setLobbyData;
        private static MethodInfo getLobbyOwner;
        private static MethodInfo getSteamId;
        private static MethodInfo getFriendName;
        private static MethodInfo getPersonaName;

        internal static bool Ready
        {
            get { return getNumMembers != null; }
        }

        internal static bool Resolve(Type idType)
        {
            if (getNumMembers != null)
            {
                return true;
            }
            if (idType == null)
            {
                return false;
            }
            steamIdType = idType;
            Assembly steamworks = idType.Assembly;
            Type mm = steamworks.GetType("Steamworks.SteamMatchmaking");
            Type user = steamworks.GetType("Steamworks.SteamUser");
            Type friends = steamworks.GetType("Steamworks.SteamFriends");
            if (mm == null || user == null)
            {
                return false;
            }
            steamIdCtor = steamIdType.GetConstructor(new[] { typeof(ulong) });
            steamIdValue = AccessTools.Field(steamIdType, "m_SteamID");
            getMemberData = AccessTools.Method(mm, "GetLobbyMemberData", new[] { steamIdType, steamIdType, typeof(string) });
            setMemberData = AccessTools.Method(mm, "SetLobbyMemberData", new[] { steamIdType, typeof(string), typeof(string) });
            getLobbyData = AccessTools.Method(mm, "GetLobbyData", new[] { steamIdType, typeof(string) });
            setLobbyData = AccessTools.Method(mm, "SetLobbyData", new[] { steamIdType, typeof(string), typeof(string) });
            getLobbyOwner = AccessTools.Method(mm, "GetLobbyOwner", new[] { steamIdType });
            getMemberByIndex = AccessTools.Method(mm, "GetLobbyMemberByIndex", new[] { steamIdType, typeof(int) });
            getSteamId = AccessTools.Method(user, "GetSteamID");
            if (friends != null)
            {
                getFriendName = AccessTools.Method(friends, "GetFriendPersonaName", new[] { steamIdType });
                getPersonaName = AccessTools.Method(friends, "GetPersonaName");
            }
            MethodInfo count = AccessTools.Method(mm, "GetNumLobbyMembers", new[] { steamIdType });
            if (steamIdCtor == null || steamIdValue == null || getMemberData == null || setMemberData == null || getLobbyData == null || setLobbyData == null
                || getLobbyOwner == null || getMemberByIndex == null || getSteamId == null || count == null)
            {
                return false;
            }
            getNumMembers = count;
            return true;
        }

        internal static object Id(ulong id)
        {
            return steamIdCtor.Invoke(new object[] { id });
        }

        internal static ulong Value(object steamId)
        {
            return steamId == null ? 0UL : (ulong)steamIdValue.GetValue(steamId);
        }

        internal static ulong LocalId()
        {
            return Value(getSteamId.Invoke(null, null));
        }

        internal static ulong Owner(ulong lobby)
        {
            return Value(getLobbyOwner.Invoke(null, new[] { Id(lobby) }));
        }

        internal static List<ulong> Members(ulong lobby)
        {
            object id = Id(lobby);
            int n = (int)getNumMembers.Invoke(null, new[] { id });
            List<ulong> list = new List<ulong>(n);
            for (int i = 0; i < n; i++)
            {
                ulong m = Value(getMemberByIndex.Invoke(null, new[] { id, (object)i }));
                if (m != 0)
                {
                    list.Add(m);
                }
            }
            return list;
        }

        internal static string MemberData(ulong lobby, ulong member, string key)
        {
            return getMemberData.Invoke(null, new[] { Id(lobby), Id(member), key }) as string ?? string.Empty;
        }

        internal static void SetMemberData(ulong lobby, string key, string value)
        {
            setMemberData.Invoke(null, new[] { Id(lobby), key, value });
        }

        internal static string LobbyData(ulong lobby, string key)
        {
            return getLobbyData.Invoke(null, new[] { Id(lobby), key }) as string ?? string.Empty;
        }

        internal static bool SetLobbyData(ulong lobby, string key, string value)
        {
            return (bool)setLobbyData.Invoke(null, new[] { Id(lobby), key, value });
        }

        internal static string Name(ulong member, bool local)
        {
            try
            {
                if (local && getPersonaName != null)
                {
                    return getPersonaName.Invoke(null, null) as string ?? string.Empty;
                }
                return getFriendName == null ? string.Empty : getFriendName.Invoke(null, new[] { Id(member) }) as string ?? string.Empty;
            }
            catch (Exception)
            {
                return string.Empty;
            }
        }
    }

    internal sealed class SteamLobbyData : ILobbyData
    {
        private readonly ulong lobby;

        internal SteamLobbyData(ulong lobby)
        {
            this.lobby = lobby;
        }

        public string Get(string key)
        {
            return Steam.LobbyData(lobby, key);
        }

        public bool Set(string key, string value)
        {
            return Steam.SetLobbyData(lobby, key, value);
        }
    }
}
