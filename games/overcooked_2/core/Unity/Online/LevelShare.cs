using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Security.Cryptography;
using System.Text;

namespace Swofty.Overcooked2.Core
{
    internal interface ILobbyData
    {
        string Get(string key);

        bool Set(string key, string value);
    }

    internal enum SharedLevelState
    {
        None,
        Incomplete,
        Ready,
    }

    internal sealed class SharedLevel
    {
        internal SharedLevelState State;
        internal string Json;
        internal string Sha;
    }

    internal static class LevelShare
    {
        internal const string PresenceKey = "swofty";
        internal const string AckKey = "swofty.ack";
        internal const string LevelKey = "swofty.level";
        internal const string CountKey = "swofty.level.n";
        internal const string ShaKey = "swofty.level.sha";
        internal const int MaxValueBytes = 8000;
        internal const int MaxChunks = 96;

        internal static string ChunkKey(int i)
        {
            return LevelKey + "." + i.ToString(CultureInfo.InvariantCulture);
        }

        internal static string Sha256(string json)
        {
            using (SHA256 sha = SHA256.Create())
            {
                byte[] hash = sha.ComputeHash(Encoding.UTF8.GetBytes(json));
                StringBuilder sb = new StringBuilder(hash.Length * 2);
                foreach (byte b in hash)
                {
                    sb.Append(b.ToString("x2", CultureInfo.InvariantCulture));
                }
                return sb.ToString();
            }
        }

        internal static List<string> Chunk(string text, int maxBytes)
        {
            List<string> chunks = new List<string>();
            int start = 0;
            int bytes = 0;
            int i = 0;
            while (i < text.Length)
            {
                char c = text[i];
                int width = char.IsHighSurrogate(c) && i + 1 < text.Length && char.IsLowSurrogate(text[i + 1]) ? 2 : 1;
                int size = width == 2 ? 4 : c < 0x80 ? 1 : c < 0x800 ? 2 : 3;
                if (bytes + size > maxBytes && i > start)
                {
                    chunks.Add(text.Substring(start, i - start));
                    start = i;
                    bytes = 0;
                }
                bytes += size;
                i += width;
            }
            if (start < text.Length || chunks.Count == 0)
            {
                chunks.Add(text.Substring(start));
            }
            return chunks;
        }

        internal static string Publish(ILobbyData lobby, string json)
        {
            if (string.IsNullOrEmpty(json))
            {
                throw new ArgumentException("no level JSON to publish");
            }
            List<string> chunks = Chunk(json, MaxValueBytes);
            if (chunks.Count > MaxChunks)
            {
                throw new InvalidOperationException("the level is " + Encoding.UTF8.GetByteCount(json) + " bytes, too big for the lobby");
            }
            int previous = Count(lobby);
            string sha = Sha256(json);
            if (chunks.Count == 1)
            {
                Require(lobby, LevelKey, json);
                Require(lobby, CountKey, string.Empty);
            }
            else
            {
                Require(lobby, LevelKey, string.Empty);
                for (int i = 0; i < chunks.Count; i++)
                {
                    Require(lobby, ChunkKey(i), chunks[i]);
                }
                Require(lobby, CountKey, chunks.Count.ToString(CultureInfo.InvariantCulture));
            }
            for (int i = chunks.Count == 1 ? 0 : chunks.Count; i < previous; i++)
            {
                lobby.Set(ChunkKey(i), string.Empty);
            }
            Require(lobby, ShaKey, sha);
            return sha;
        }

        private static void Require(ILobbyData lobby, string key, string value)
        {
            if (!lobby.Set(key, value))
            {
                throw new InvalidOperationException("Steam refused the lobby value " + key);
            }
        }

        internal static void Clear(ILobbyData lobby)
        {
            int previous = Count(lobby);
            lobby.Set(LevelKey, string.Empty);
            lobby.Set(CountKey, string.Empty);
            for (int i = 0; i < previous; i++)
            {
                lobby.Set(ChunkKey(i), string.Empty);
            }
            lobby.Set(ShaKey, string.Empty);
        }

        internal static SharedLevel Read(ILobbyData lobby)
        {
            SharedLevel level = new SharedLevel();
            string sha = lobby.Get(ShaKey) ?? string.Empty;
            string countText = lobby.Get(CountKey);
            int count = Count(lobby);
            string json;
            if (count > 0)
            {
                StringBuilder sb = new StringBuilder();
                for (int i = 0; i < count; i++)
                {
                    string part = lobby.Get(ChunkKey(i));
                    if (string.IsNullOrEmpty(part))
                    {
                        level.State = SharedLevelState.Incomplete;
                        return level;
                    }
                    sb.Append(part);
                }
                json = sb.ToString();
                if (sha.Length == 0)
                {
                    level.State = SharedLevelState.Incomplete;
                    return level;
                }
            }
            else if (!string.IsNullOrEmpty(countText))
            {
                level.State = SharedLevelState.Incomplete;
                return level;
            }
            else
            {
                json = lobby.Get(LevelKey);
                if (string.IsNullOrEmpty(json))
                {
                    level.State = sha.Length == 0 ? SharedLevelState.None : SharedLevelState.Incomplete;
                    return level;
                }
            }
            string actual = Sha256(json);
            if (sha.Length > 0 && !string.Equals(sha, actual, StringComparison.OrdinalIgnoreCase))
            {
                level.State = SharedLevelState.Incomplete;
                return level;
            }
            level.State = SharedLevelState.Ready;
            level.Json = json;
            level.Sha = actual;
            return level;
        }

        internal static int Count(ILobbyData lobby)
        {
            string text = lobby.Get(CountKey);
            int n;
            if (string.IsNullOrEmpty(text) || !int.TryParse(text, NumberStyles.None, CultureInfo.InvariantCulture, out n) || n < 0 || n > MaxChunks)
            {
                return 0;
            }
            return n;
        }

        internal static string PresenceValue(string coreVersion)
        {
            return "{\"core\":" + Json.Quote(coreVersion ?? "unknown") + "}";
        }

        internal static string PresenceCore(string value)
        {
            if (string.IsNullOrEmpty(value))
            {
                return null;
            }
            try
            {
                Dictionary<string, object> obj = Json.Parse(value) as Dictionary<string, object>;
                object core;
                if (obj != null && obj.TryGetValue("core", out core) && core is string && ((string)core).Length > 0)
                {
                    return (string)core;
                }
            }
            catch (JsonException)
            {
            }
            return "unknown";
        }

        internal static string AckReady(string sha)
        {
            return sha ?? string.Empty;
        }

        internal static string AckFailed(string sha, string reason)
        {
            return "!" + sha + " " + OneLine(reason);
        }

        internal static bool IsAckFor(string ack, string sha, out string failure)
        {
            failure = null;
            if (string.IsNullOrEmpty(ack))
            {
                return string.IsNullOrEmpty(sha);
            }
            if (ack[0] == '!')
            {
                int space = ack.IndexOf(' ');
                string acked = space < 0 ? ack.Substring(1) : ack.Substring(1, space - 1);
                if (!string.Equals(acked, sha, StringComparison.OrdinalIgnoreCase))
                {
                    return false;
                }
                failure = space < 0 ? "unknown error" : ack.Substring(space + 1);
                return true;
            }
            return string.Equals(ack, sha ?? string.Empty, StringComparison.OrdinalIgnoreCase);
        }

        internal static string OneLine(string text)
        {
            if (string.IsNullOrEmpty(text))
            {
                return "unknown error";
            }
            string line = text.Replace('\r', ' ').Replace('\n', ' ').Trim();
            return line.Length > 200 ? line.Substring(0, 200) : line;
        }
    }

    internal sealed class LevelReceiver<T> where T : class
    {
        private readonly Func<string, T> parse;

        internal LevelReceiver(Func<string, T> parse)
        {
            this.parse = parse;
        }

        internal string Sha { get; private set; }

        internal T Level { get; private set; }

        internal LevelEnvelope Envelope { get; private set; }

        internal string Error { get; private set; }

        internal void Reset()
        {
            Sha = null;
            Level = null;
            Envelope = null;
            Error = null;
        }

        internal bool Update(ILobbyData lobby, out string ack)
        {
            ack = null;
            SharedLevel shared = LevelShare.Read(lobby);
            if (shared.State == SharedLevelState.Incomplete)
            {
                return false;
            }
            if (shared.State == SharedLevelState.None)
            {
                bool changed = Sha != null;
                Reset();
                ack = string.Empty;
                return changed;
            }
            if (shared.Sha == Sha)
            {
                return false;
            }
            Reset();
            Sha = shared.Sha;
            try
            {
                Envelope = LevelEnvelope.Parse(shared.Json);
                Level = parse(shared.Json);
                if (Level == null)
                {
                    throw new FormatException("the level could not be read");
                }
                ack = LevelShare.AckReady(Sha);
            }
            catch (Exception e)
            {
                Level = null;
                Envelope = null;
                Error = e.Message;
                ack = LevelShare.AckFailed(Sha, e.Message);
            }
            return true;
        }

        internal T LevelFor(string scene)
        {
            return Level != null && Envelope != null && !string.IsNullOrEmpty(scene) && Envelope.Scene == scene ? Level : null;
        }
    }

    internal sealed class LevelEnvelope
    {
        internal string Id;
        internal string Name;
        internal string Scene;
        internal int Version;

        internal static LevelEnvelope Parse(string json)
        {
            Dictionary<string, object> obj;
            try
            {
                obj = Json.Parse(json) as Dictionary<string, object>;
            }
            catch (JsonException e)
            {
                throw new FormatException("the level is not JSON: " + e.Message);
            }
            if (obj == null)
            {
                throw new FormatException("the level is not a JSON object");
            }
            LevelEnvelope env = new LevelEnvelope();
            env.Id = Text(obj, "id");
            env.Name = Text(obj, "name") ?? env.Id;
            object version;
            if (obj.TryGetValue("version", out version) && version is double)
            {
                env.Version = (int)(double)version;
            }
            object b;
            Dictionary<string, object> baseObj = obj.TryGetValue("base", out b) ? b as Dictionary<string, object> : null;
            env.Scene = baseObj == null ? null : Text(baseObj, "scene");
            if (string.IsNullOrEmpty(env.Id))
            {
                throw new FormatException("the level has no id");
            }
            if (string.IsNullOrEmpty(env.Scene))
            {
                throw new FormatException("the level has no base scene");
            }
            return env;
        }

        private static string Text(Dictionary<string, object> obj, string key)
        {
            object v;
            return obj.TryGetValue(key, out v) ? v as string : null;
        }
    }

    internal enum GateState
    {
        Ready,
        Waiting,
        Failed,
    }

    internal sealed class GateMember
    {
        internal string Name;
        internal bool IsLocal;
        internal bool OnSwofty;
        internal string Ack;
    }

    internal sealed class GateResult
    {
        internal GateState State;
        internal string Reason;
        internal List<string> Waiting = new List<string>();
    }

    internal static class LevelGate
    {
        internal static GateResult Check(IList<GateMember> members, string sha)
        {
            GateResult result = new GateResult();
            result.State = GateState.Ready;
            foreach (GateMember m in members)
            {
                if (m.IsLocal || !m.OnSwofty)
                {
                    continue;
                }
                string failure;
                if (!LevelShare.IsAckFor(m.Ack, sha, out failure))
                {
                    result.Waiting.Add(m.Name);
                    if (result.State == GateState.Ready)
                    {
                        result.State = GateState.Waiting;
                    }
                }
                else if (failure != null)
                {
                    result.State = GateState.Failed;
                    result.Reason = m.Name + " can't load this level: " + failure;
                    return result;
                }
            }
            return result;
        }

        internal static int NotOnSwofty(IList<GateMember> members)
        {
            int n = 0;
            foreach (GateMember m in members)
            {
                if (!m.IsLocal && !m.OnSwofty)
                {
                    n++;
                }
            }
            return n;
        }

        internal static string RefusalForMissing(int notOnSwofty)
        {
            if (notOnSwofty == 1)
            {
                return "One player isn't on Swofty Launcher";
            }
            return Number(notOnSwofty) + " players aren't on Swofty Launcher";
        }

        private static string Number(int n)
        {
            string[] words = { "No", "One", "Two", "Three", "Four" };
            return n >= 0 && n < words.Length ? words[n] : n.ToString(CultureInfo.InvariantCulture);
        }
    }

    internal sealed class FakeMember
    {
        internal string Name;
        internal bool OnSwofty;
    }

    internal static class FakeMembers
    {
        internal const string Variable = "SWOFTY_OC2_FAKE_MEMBERS";

        internal static List<FakeMember> Parse(string value)
        {
            List<FakeMember> list = new List<FakeMember>();
            if (string.IsNullOrEmpty(value))
            {
                return list;
            }
            foreach (string raw in value.Split(','))
            {
                string entry = raw.Trim();
                if (entry.Length == 0 || list.Count >= 3)
                {
                    continue;
                }
                int colon = entry.LastIndexOf(':');
                FakeMember m = new FakeMember();
                m.Name = colon < 0 ? entry : entry.Substring(0, colon).Trim();
                string state = colon < 0 ? "none" : entry.Substring(colon + 1).Trim().ToLowerInvariant();
                m.OnSwofty = state == "swofty" || state == "on" || state == "yes";
                if (m.Name.Length == 0)
                {
                    m.Name = "Player " + (list.Count + 2).ToString(CultureInfo.InvariantCulture);
                }
                list.Add(m);
            }
            return list;
        }
    }

    internal static class Outbox
    {
        private static int counter;

        internal static string Directory(string sessionPath)
        {
            if (string.IsNullOrEmpty(sessionPath))
            {
                return null;
            }
            string dir = Path.GetDirectoryName(Path.GetFullPath(sessionPath));
            return string.IsNullOrEmpty(dir) ? null : Path.Combine(dir, "outbox");
        }

        internal static string Write(string dir, string json)
        {
            if (string.IsNullOrEmpty(dir))
            {
                return null;
            }
            System.IO.Directory.CreateDirectory(dir);
            long ms = (long)(DateTime.UtcNow - new DateTime(1970, 1, 1, 0, 0, 0, DateTimeKind.Utc)).TotalMilliseconds;
            int n = System.Threading.Interlocked.Increment(ref counter);
            string name = ms.ToString(CultureInfo.InvariantCulture) + "-" + n.ToString(CultureInfo.InvariantCulture) + ".json";
            string path = Path.Combine(dir, name);
            string tmp = path + ".tmp";
            File.WriteAllText(tmp, json + "\n", new UTF8Encoding(false));
            File.Move(tmp, path);
            return path;
        }

        internal static string LevelRefused(string id, string reason)
        {
            return "{\"event\": \"level_refused\", \"id\": " + Json.Quote(id) + ", \"reason\": " + Json.Quote(reason) + "}";
        }
    }
}
