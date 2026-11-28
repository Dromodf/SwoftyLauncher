using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using Swofty.Overcooked2.Core;
using Xunit;

namespace Swofty.Overcooked2.Tests
{
    public class OnlineTests : HostTest
    {
        private sealed class FakeLobby : ILobbyData
        {
            internal readonly Dictionary<string, string> Values = new Dictionary<string, string>();
            internal readonly List<string> Writes = new List<string>();
            internal string Refuse;

            public string Get(string key)
            {
                string v;
                return Values.TryGetValue(key, out v) ? v : string.Empty;
            }

            public bool Set(string key, string value)
            {
                if (key == Refuse || Encoding.UTF8.GetByteCount(value) > 8192)
                {
                    return false;
                }
                Writes.Add(key);
                if (string.IsNullOrEmpty(value))
                {
                    Values.Remove(key);
                }
                else
                {
                    Values[key] = value;
                }
                return true;
            }

            internal FakeLobby Copy()
            {
                FakeLobby c = new FakeLobby();
                foreach (KeyValuePair<string, string> kv in Values)
                {
                    c.Values[kv.Key] = kv.Value;
                }
                return c;
            }
        }

        private sealed class Parsed
        {
            internal string Json;
        }

        public OnlineTests()
        {
            Lobby.ResetForTests();
        }

        private static string Level(string id, string scene, int padding)
        {
            return "{\"schema\": 1, \"game\": \"overcooked_2\", \"id\": \"" + id + "\", \"name\": \"Pass the Plates\", \"version\": 3, \"base\": {\"scene\": \"" + scene
                + "\", \"title\": \"1-1\"}, \"layout\": {\"pad\": \"" + new string('x', padding) + "\"}}";
        }

        private static string Mixed(int length)
        {
            StringBuilder sb = new StringBuilder();
            string[] parts = { "a", "é", "日", "\U0001F373" };
            int i = 0;
            while (sb.Length < length)
            {
                sb.Append(parts[i++ % parts.Length]);
            }
            return sb.ToString();
        }

        [Fact]
        public void ChunksStayUnderTheSteamValueLimitAndRejoin()
        {
            string text = Mixed(60000);
            List<string> chunks = LevelShare.Chunk(text, LevelShare.MaxValueBytes);

            Assert.True(chunks.Count > 1);
            Assert.All(chunks, c => Assert.True(Encoding.UTF8.GetByteCount(c) <= LevelShare.MaxValueBytes));
            Assert.All(chunks, c => Assert.False(char.IsHighSurrogate(c[c.Length - 1])));
            Assert.Equal(text, string.Concat(chunks));
            Assert.Single(LevelShare.Chunk("{}", LevelShare.MaxValueBytes));
        }

        [Fact]
        public void ASmallLevelIsOneValueWithItsSha()
        {
            FakeLobby lobby = new FakeLobby();
            string json = Level("a1b2c3d4e5f6", "s_dynamic_stage_01", 100);

            string sha = LevelShare.Publish(lobby, json);
            SharedLevel read = LevelShare.Read(lobby);

            Assert.Equal(json, lobby.Get(LevelShare.LevelKey));
            Assert.Equal(string.Empty, lobby.Get(LevelShare.CountKey));
            Assert.Equal(sha, lobby.Get(LevelShare.ShaKey));
            Assert.Equal(64, sha.Length);
            Assert.Equal(SharedLevelState.Ready, read.State);
            Assert.Equal(json, read.Json);
            Assert.Equal(sha, read.Sha);
        }

        [Fact]
        public void ABigLevelIsChunkedAndRoundTrips()
        {
            FakeLobby lobby = new FakeLobby();
            string json = Level("a1b2c3d4e5f6", "s_dynamic_stage_01", 500 * 1024);

            string sha = LevelShare.Publish(lobby, json);
            SharedLevel read = LevelShare.Read(lobby);

            int n = int.Parse(lobby.Get(LevelShare.CountKey));
            Assert.True(n > 60);
            Assert.Equal(string.Empty, lobby.Get(LevelShare.LevelKey));
            Assert.Equal(LevelShare.ShaKey, lobby.Writes.Last());
            Assert.Equal(SharedLevelState.Ready, read.State);
            Assert.Equal(json, read.Json);
            Assert.Equal(sha, read.Sha);
        }

        [Fact]
        public void ASmallerLevelClearsTheOldChunks()
        {
            FakeLobby lobby = new FakeLobby();
            LevelShare.Publish(lobby, Level("aaaaaaaaaaaa", "s1", 40000));
            string small = Level("bbbbbbbbbbbb", "s2", 10);

            LevelShare.Publish(lobby, small);

            Assert.DoesNotContain(lobby.Values.Keys, k => k.StartsWith(LevelShare.LevelKey + ".", StringComparison.Ordinal) && char.IsDigit(k[k.Length - 1]));
            Assert.Equal(small, LevelShare.Read(lobby).Json);
        }

        [Fact]
        public void HalfArrivedOrTamperedDataIsNotReady()
        {
            FakeLobby lobby = new FakeLobby();
            LevelShare.Publish(lobby, Level("a1b2c3d4e5f6", "s1", 30000));

            FakeLobby missing = lobby.Copy();
            missing.Values.Remove(LevelShare.ChunkKey(1));
            FakeLobby noSha = lobby.Copy();
            noSha.Values.Remove(LevelShare.ShaKey);
            FakeLobby tampered = lobby.Copy();
            tampered.Values[LevelShare.ChunkKey(0)] = "x" + tampered.Values[LevelShare.ChunkKey(0)].Substring(1);
            FakeLobby shaFirst = new FakeLobby();
            shaFirst.Values[LevelShare.ShaKey] = lobby.Get(LevelShare.ShaKey);

            Assert.Equal(SharedLevelState.Incomplete, LevelShare.Read(missing).State);
            Assert.Equal(SharedLevelState.Incomplete, LevelShare.Read(noSha).State);
            Assert.Equal(SharedLevelState.Incomplete, LevelShare.Read(tampered).State);
            Assert.Equal(SharedLevelState.Incomplete, LevelShare.Read(shaFirst).State);
            Assert.Equal(SharedLevelState.None, LevelShare.Read(new FakeLobby()).State);
        }

        [Fact]
        public void APlainSingleValueWithoutShaIsAccepted()
        {
            FakeLobby lobby = new FakeLobby();
            string json = Level("a1b2c3d4e5f6", "s1", 5);
            lobby.Values[LevelShare.LevelKey] = json;

            SharedLevel read = LevelShare.Read(lobby);

            Assert.Equal(SharedLevelState.Ready, read.State);
            Assert.Equal(LevelShare.Sha256(json), read.Sha);
        }

        [Fact]
        public void ClearRemovesEverything()
        {
            FakeLobby lobby = new FakeLobby();
            LevelShare.Publish(lobby, Level("a1b2c3d4e5f6", "s1", 20000));

            LevelShare.Clear(lobby);

            Assert.Empty(lobby.Values);
            Assert.Equal(SharedLevelState.None, LevelShare.Read(lobby).State);
        }

        [Fact]
        public void TooBigOrRefusedLevelsThrow()
        {
            FakeLobby lobby = new FakeLobby();
            Assert.Throws<InvalidOperationException>(() => LevelShare.Publish(lobby, Level("a1b2c3d4e5f6", "s1", 800 * 1024)));
            FakeLobby refusing = new FakeLobby();
            refusing.Refuse = LevelShare.ShaKey;
            Assert.Throws<InvalidOperationException>(() => LevelShare.Publish(refusing, Level("a1b2c3d4e5f6", "s1", 10)));
        }

        [Fact]
        public void PresenceCarriesTheCoreVersion()
        {
            string value = LevelShare.PresenceValue("0.2.0");

            Assert.Equal("{\"core\":\"0.2.0\"}", value);
            Assert.Equal("0.2.0", LevelShare.PresenceCore(value));
            Assert.Equal("unknown", LevelShare.PresenceCore("yes"));
            Assert.Null(LevelShare.PresenceCore(string.Empty));
        }

        [Fact]
        public void AcksNameTheLevelTheyAnswer()
        {
            string failure;
            Assert.True(LevelShare.IsAckFor(LevelShare.AckReady("abc"), "abc", out failure));
            Assert.Null(failure);
            Assert.False(LevelShare.IsAckFor("old", "abc", out failure));
            Assert.True(LevelShare.IsAckFor(string.Empty, string.Empty, out failure));
            Assert.False(LevelShare.IsAckFor(string.Empty, "abc", out failure));
            Assert.True(LevelShare.IsAckFor(LevelShare.AckFailed("abc", "unknown kind \"oven\"\nat 3"), "abc", out failure));
            Assert.Equal("unknown kind \"oven\" at 3", failure);
        }

        [Fact]
        public void TheGateWaitsForEverySwoftyPlayerAndIgnoresTheRest()
        {
            List<GateMember> members = new List<GateMember>
            {
                new GateMember { Name = "Me", IsLocal = true, OnSwofty = true },
                new GateMember { Name = "Alex", OnSwofty = true, Ack = "abc" },
                new GateMember { Name = "Sam", OnSwofty = true, Ack = string.Empty },
                new GateMember { Name = "Kim", OnSwofty = false },
            };

            GateResult waiting = LevelGate.Check(members, "abc");
            members[2].Ack = "abc";
            GateResult ready = LevelGate.Check(members, "abc");
            members[1].Ack = LevelShare.AckFailed("abc", "unknown kind oven");
            GateResult failed = LevelGate.Check(members, "abc");

            Assert.Equal(GateState.Waiting, waiting.State);
            Assert.Equal(new[] { "Sam" }, waiting.Waiting);
            Assert.Equal(GateState.Ready, ready.State);
            Assert.Equal(GateState.Failed, failed.State);
            Assert.Equal("Alex can't load this level: unknown kind oven", failed.Reason);
            Assert.Equal(1, LevelGate.NotOnSwofty(members));
            Assert.Equal("Two players aren't on Swofty Launcher", LevelGate.RefusalForMissing(2));
            Assert.Equal("One player isn't on Swofty Launcher", LevelGate.RefusalForMissing(1));
        }

        [Fact]
        public void TheGateForADroppedLevelWaitsForEmptyAcks()
        {
            List<GateMember> members = new List<GateMember> { new GateMember { Name = "Alex", OnSwofty = true, Ack = "abc" } };

            Assert.Equal(GateState.Waiting, LevelGate.Check(members, string.Empty).State);
            members[0].Ack = string.Empty;
            Assert.Equal(GateState.Ready, LevelGate.Check(members, string.Empty).State);
        }

        [Fact]
        public void AClientFollowsARecordedHostLobby()
        {
            FakeLobby hostSide = new FakeLobby();
            LevelReceiver<Parsed> client = new LevelReceiver<Parsed>(json => new Parsed { Json = json });
            string json = Level("a1b2c3d4e5f6", "s_dynamic_stage_01", 30000);
            string ack;

            Assert.False(client.Update(hostSide.Copy(), out ack));
            Assert.Equal(string.Empty, ack);

            string sha = LevelShare.Publish(hostSide, json);
            FakeLobby partial = hostSide.Copy();
            partial.Values.Remove(LevelShare.ChunkKey(2));
            Assert.False(client.Update(partial, out ack));
            Assert.Null(ack);

            Assert.True(client.Update(hostSide.Copy(), out ack));
            Assert.Equal(sha, ack);
            Assert.Equal(json, client.LevelFor("s_dynamic_stage_01").Json);
            Assert.Null(client.LevelFor("s_dynamic_stage_02"));
            Assert.Equal("a1b2c3d4e5f6", client.Envelope.Id);
            Assert.False(client.Update(hostSide.Copy(), out ack));

            List<GateMember> members = new List<GateMember> { new GateMember { Name = "Client", OnSwofty = true, Ack = sha } };
            Assert.Equal(GateState.Ready, LevelGate.Check(members, sha).State);

            LevelShare.Clear(hostSide);
            Assert.True(client.Update(hostSide.Copy(), out ack));
            Assert.Equal(string.Empty, ack);
            Assert.Null(client.LevelFor("s_dynamic_stage_01"));
        }

        [Fact]
        public void AClientRefusesALevelItCannotRead()
        {
            FakeLobby hostSide = new FakeLobby();
            LevelReceiver<Parsed> client = new LevelReceiver<Parsed>(json => { throw new FormatException("unknown kind \"oven\""); });
            string sha = LevelShare.Publish(hostSide, Level("a1b2c3d4e5f6", "s1", 10));
            string ack;

            Assert.True(client.Update(hostSide, out ack));

            string failure;
            Assert.True(LevelShare.IsAckFor(ack, sha, out failure));
            Assert.Equal("unknown kind \"oven\"", failure);
            Assert.Null(client.LevelFor("s1"));
            FakeLobby noBase = new FakeLobby();
            LevelShare.Publish(noBase, "{\"id\": \"a1b2c3d4e5f6\"}");
            Assert.True(new LevelReceiver<Parsed>(j => new Parsed()).Update(noBase, out ack));
            Assert.StartsWith("!", ack);
        }

        [Fact]
        public void FakeMembersParse()
        {
            List<FakeMember> fakes = FakeMembers.Parse(" Alex:swofty, Sam:none ,Kim,:on,Extra:on");

            Assert.Equal(new[] { "Alex", "Sam", "Kim" }, fakes.Select(f => f.Name));
            Assert.Equal(new[] { true, false, false }, fakes.Select(f => f.OnSwofty));
            Assert.Empty(FakeMembers.Parse(null));
        }

        [Fact]
        public void OutboxEventsAreWholeJsonFiles()
        {
            string session = Path.Combine(Root, "sessions", "s1", "session.json");
            string dir = Outbox.Directory(session);

            string a = Outbox.Write(dir, Outbox.LevelRefused("a1b2c3d4e5f6", "One player isn't on Swofty Launcher"));
            string b = Outbox.Write(dir, Outbox.LevelRefused("a1b2c3d4e5f6", "Two players aren't on Swofty Launcher"));

            Assert.Equal(Path.Combine(Root, "sessions", "s1", "outbox"), dir);
            string[] files = Directory.GetFiles(dir);
            Assert.Equal(2, files.Length);
            Assert.Contains(a, files);
            Assert.Contains(b, files);
            Assert.Matches(@"^\d+-\d+\.json$", Path.GetFileName(a));
            Dictionary<string, object> first = (Dictionary<string, object>)Json.Parse(File.ReadAllText(a));
            Dictionary<string, object> refused = (Dictionary<string, object>)Json.Parse(File.ReadAllText(b));
            Assert.Equal("One player isn't on Swofty Launcher", first["reason"]);
            Assert.Equal("level_refused", refused["event"]);
            Assert.Equal("a1b2c3d4e5f6", refused["id"]);
            Assert.Equal("Two players aren't on Swofty Launcher", refused["reason"]);
        }

        [Fact]
        public void TheEnvelopeNeedsAnIdAndABaseScene()
        {
            LevelEnvelope env = LevelEnvelope.Parse(Level("a1b2c3d4e5f6", "s_dynamic_stage_01", 1));

            Assert.Equal("a1b2c3d4e5f6", env.Id);
            Assert.Equal("Pass the Plates", env.Name);
            Assert.Equal("s_dynamic_stage_01", env.Scene);
            Assert.Equal(3, env.Version);
            Assert.Throws<FormatException>(() => LevelEnvelope.Parse("[]"));
            Assert.Throws<FormatException>(() => LevelEnvelope.Parse("{\"base\": {\"scene\": \"s\"}}"));
            Assert.Throws<FormatException>(() => LevelEnvelope.Parse("{\"id\": \"x\"}"));
            Assert.Throws<FormatException>(() => LevelEnvelope.Parse("not json"));
        }

        [Fact]
        public void LobbyTellsAddonsOnlyAboutChanges()
        {
            int changes = 0;
            Lobby.Changed += () => changes++;
            List<LobbyMember> members = new List<LobbyMember>
            {
                new LobbyMember(1, "Me", true, true, "0.2.0"),
                new LobbyMember(2, "Sam", false, false, null),
            };

            Assert.True(Lobby.Set(true, true, members));
            Assert.False(Lobby.Set(true, true, new List<LobbyMember>(members)));
            members[1] = new LobbyMember(2, "Sam", false, false, "0.2.0");
            Assert.True(Lobby.Set(true, true, members));

            Assert.Equal(2, changes);
            Assert.True(Lobby.Online);
            Assert.True(Lobby.IsHost);
            Assert.True(Lobby.Members.All(m => m.OnSwofty));
            Assert.Throws<NotSupportedException>(() => Lobby.Members.Add(new LobbyMember(3, "X", false, false, null)));
            Assert.False(new LobbyMember(4, null, false, false, string.Empty).OnSwofty);
        }
    }
}
