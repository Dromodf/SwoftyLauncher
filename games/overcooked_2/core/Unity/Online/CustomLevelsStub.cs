using System;

namespace Swofty.Overcooked2.Core
{
    internal sealed class LevelFile
    {
        internal string Json;
    }

    internal static class CustomLevels
    {
        public static LevelFile Current { get; private set; }

        public static LevelFile Pending { get; private set; }

        public static event Action<LevelFile> Armed;

        public static Func<int> SwoftyPlayers;

        public static void Arm(LevelFile level)
        {
            Pending = level;
            Action<LevelFile> handlers = Armed;
            if (handlers != null)
            {
                handlers(level);
            }
        }

        public static void Disarm()
        {
            Pending = null;
        }

        public static LevelFile Parse(string json)
        {
            if (!(Json.Parse(json) is System.Collections.Generic.Dictionary<string, object>))
            {
                throw new FormatException("the level is not a JSON object");
            }
            LevelFile level = new LevelFile();
            level.Json = json;
            return level;
        }

        public static string ToJson(LevelFile level)
        {
            return level.Json;
        }

        public static void Play(LevelFile level)
        {
            Arm(level);
        }
    }
}
