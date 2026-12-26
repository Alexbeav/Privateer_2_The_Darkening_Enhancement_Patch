using System;
using System.Collections.Generic;
using System.Diagnostics.Eventing.Reader;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
using Microsoft.Win32;

namespace P2Launcher
{
    /// <summary>One text file with what somebody needs who looks for a fault. It stays on this computer; the player reads it and passes it on.</summary>
    public static class Report
    {
        const int MaxLog = 64 << 10, MaxIni = 256 << 10;

        [StructLayout(LayoutKind.Sequential)]
        class MEMORYSTATUSEX { public int Length = 64; public int Load; public ulong Total, Free, a, b, c, d, e; }
        [DllImport("kernel32")]
        static extern bool GlobalMemoryStatusEx([In, Out] MEMORYSTATUSEX status);

        public static string Write(Game game, ModList mods)
        {
            string folder = Path.Combine(game.DataFolder, "reports");
            Directory.CreateDirectory(folder);
            string path = Path.Combine(folder, "privateer2-report-" + DateTime.Now.ToString("yyyyMMdd-HHmmss", CultureInfo.InvariantCulture) + ".txt");
            File.WriteAllText(path, Make(game, mods), new UTF8Encoding(true));
            return path;
        }

        public static string Make(Game game, ModList mods)
        {
            var text = new StringBuilder();
            void line(string s = "") => text.Append(s).Append("\r\n");
            // One part that cannot be read does not cost the rest.
            void part(string title, Action write)
            {
                line();
                line("== " + title + " ==");
                try { write(); }
                catch (Exception error) when (!(error is OutOfMemoryException)) { line("cannot be read: " + error.Message); }
            }

            line("Privateer 2 Enhancement Patch: report of " + DateTime.Now.ToString("yyyy-MM-dd HH:mm", CultureInfo.InvariantCulture));
            line("Names of the Windows user and the computer are taken out. Look through it before you pass it on.");
            part("Versions", () =>
            {
                line("Launcher: " + typeof(Report).Assembly.GetName().Version);
                // The one that is running, wherever it was started from.
                line(FileLine(typeof(Report).Assembly.Location));
                long v = game.PatchVersion;
                line("Patch: " + (v == 0 ? "missing" : v / 1000000000 + "." + v / 1000000 % 1000 + "." + v / 1000 % 1000 + "." + v % 1000));
                foreach (string name in new[] { "p2den.dll", "DARK.EXE", "WAIL32.dll", "MSS32.dll", "libvlc.dll" })
                    line(FileLine(Path.Combine(game.Folder, name)));
                line("Settings and saved games are " + (game.DataFolder == game.Folder ? "in the game's folder" : "in the user's folder"));
            });
            part("Computer", () =>
            {
                using (RegistryKey windows = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry64).OpenSubKey(@"SOFTWARE\Microsoft\Windows NT\CurrentVersion"))
                {
                    int.TryParse(windows?.GetValue("CurrentBuildNumber") as string, out int build);
                    line("Windows: " + (build >= 22000 ? "11" : "10 or older") + ", build " + build + "." + windows?.GetValue("UBR") + ", " + windows?.GetValue("EditionID"));
                }
                var memory = new MEMORYSTATUSEX();
                if (GlobalMemoryStatusEx(memory))
                    line("Memory: " + (memory.Total >> 20) + " MB, " + (memory.Free >> 20) + " MB free");
                using (RegistryKey cards = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry64).OpenSubKey(@"SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}"))
                    foreach (string number in cards.GetSubKeyNames().Where(n => Regex.IsMatch(n, @"^\d{4}$")))
                        using (RegistryKey card = cards.OpenSubKey(number))
                            line("Graphics: " + card.GetValue("DriverDesc") + ", driver " + card.GetValue("DriverVersion") + " of " + card.GetValue("DriverDate") +
                                (card.GetValue("HardwareInformation.qwMemorySize") is long size ? ", " + (size >> 20) + " MB" : ""));
                foreach (var screen in MainWindow.CurrentScreens())
                    line("Screen: " + screen);
            });
            part("Mods", () =>
            {
                mods.Load(true);
                if (mods.IsUnreadable)
                    line("mods.ini cannot be read, so all are off");
                foreach (Mod mod in mods.Mods)
                    line((mod.IsOn ? "on   " : "off  ") + FileLine(Path.Combine(game.ModsFolder, mod.FileName)) + ", " + mod.Name + " " + mod.Version + (mod.Skipped == "" ? "" : ", skipped: " + mod.Skipped));
                if (mods.Mods.Count == 0)
                    line("none");
            });
            part("Crashes of the game, from Windows' own log", () =>
            {
                var crashes = Crashes().ToList();
                crashes.ForEach(c => line(c));
                if (crashes.Count == 0)
                    line("none in the last 30 days");
            });
            foreach (string file in new[] { game.MainIni, game.UserIni })
                part("Settings: " + Path.GetFileName(file), () => line(File.Exists(file) ? ReadEnd(file, MaxIni) : "missing"));
            string log = Path.Combine(game.DataFolder, "p2_dark_en");
            foreach (string file in new[] { log + ".log", log + ".1.log", log + ".2.log", log + ".3.log" }.Where(File.Exists))
                part("Log: " + Path.GetFileName(file) + " of " + File.GetLastWriteTime(file).ToString("yyyy-MM-dd HH:mm", CultureInfo.InvariantCulture), () => line(ReadEnd(file, MaxLog)));
            return Hide(text.ToString());
        }

        static string FileLine(string path)
        {
            if (!File.Exists(path))
                return Path.GetFileName(path) + ": missing";
            using (var file = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite))
            using (SHA256 hash = SHA256.Create())
                return Path.GetFileName(path) + ": " + file.Length + " bytes, SHA-256 " + BitConverter.ToString(hash.ComputeHash(file)).Replace("-", "").ToLowerInvariant();
        }

        /// <summary>The end of a text file, also while the game has it open.</summary>
        static string ReadEnd(string path, int most)
        {
            using (var file = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete))
            {
                bool isCut = file.Length > most;
                if (isCut)
                    file.Seek(-most, SeekOrigin.End);
                string text = new StreamReader(file, Encoding.Default, true).ReadToEnd();
                return ((isCut ? "(only the end)\n" : "") + text).Replace("\r\n", "\n").Replace("\0", "").Replace("\n", "\r\n").TrimEnd();
            }
        }

        static IEnumerable<string> Crashes()
        {
            var query = new EventLogQuery("Application", PathType.LogName, "*[System[Provider[@Name='Application Error'] and TimeCreated[timediff(@SystemTime) <= 2592000000]]]") { ReverseDirection = true };
            using (var reader = new EventLogReader(query))
            {
                int found = 0;
                for (EventRecord entry; found < 5 && (entry = reader.ReadEvent()) != null;)
                    using (entry)
                    {
                        // Program, its version and time, module, its version and time, code, offset.
                        var values = entry.Properties.Select(p => Convert.ToString(p.Value, CultureInfo.InvariantCulture)).ToList();
                        if (values.Count < 8 || !values[0].Equals("DARK.EXE", StringComparison.OrdinalIgnoreCase))
                            continue;
                        found++;
                        yield return entry.TimeCreated?.ToString("yyyy-MM-dd HH:mm", CultureInfo.InvariantCulture) + "  in " + values[3] + " " + values[4] + ", code " + values[6] + ", offset " + values[7];
                    }
            }
        }

        /// <summary>Takes out what names a person or a computer.</summary>
        public static string Hide(string text) => Hide(text, Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), Environment.UserName, Environment.MachineName);

        public static string Hide(string text, string profile, string user, string computer)
        {
            string replace(string from, string by, bool isWord) => string.IsNullOrEmpty(from) ? text :
                Regex.Replace(text, (isWord ? @"(?<![\p{L}\p{N}])" : "") + Regex.Escape(from) + (isWord ? @"(?![\p{L}\p{N}])" : ""), by.Replace("$", "$$"), RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);
            text = replace(profile, "<user's folder>", false);
            text = Regex.Replace(text, @"(?i)([\\/]Users[\\/])[^\\/\r\n:*?""<>|]+", "$1<user>");
            text = replace(user, "<user>", true);
            return replace(computer, "<computer>", true);
        }
    }
}
