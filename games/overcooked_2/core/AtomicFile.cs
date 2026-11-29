using System;
using System.IO;
using System.Threading;

namespace Swofty.Overcooked2.Core
{
    internal static class AtomicFile
    {
        internal const int Attempts = 8;

        internal static void Write(string path, byte[] bytes)
        {
            string tmp = path + ".tmp";
            File.WriteAllBytes(tmp, bytes);
            for (int attempt = 1; attempt <= Attempts; attempt++)
            {
                try
                {
                    if (File.Exists(path))
                    {
                        File.Delete(path);
                    }
                    File.Move(tmp, path);
                    return;
                }
                catch (IOException)
                {
                }
                catch (UnauthorizedAccessException)
                {
                }
                Thread.Sleep(15 * attempt);
            }
            File.WriteAllBytes(path, bytes);
            try
            {
                File.Delete(tmp);
            }
            catch (Exception)
            {
            }
        }
    }
}
