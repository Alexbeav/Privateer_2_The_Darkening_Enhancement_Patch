using Microsoft.Win32;
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Security;
using System.Text;
using System.Text.RegularExpressions;

namespace P2Launcher
{
    // Match the exact Windows game in the client registration. A copied executable
    // must never start a different installation just because it has the same name.
    public sealed class Storefront
    {
        public readonly string Store, Folder;
        public readonly bool Registered;
        public string Client => Store == "Steam" ? "Steam" : "GOG Galaxy";

        internal Storefront(string store, string folder, bool registered)
        {
            Store = store;
            Folder = folder;
            Registered = registered;
        }

        internal static Func<List<Storefront>> Installed = Scan;

        internal static Storefront At(string folder)
        {
            string path = Path.GetFullPath(folder).TrimEnd('\\');
            return Installed().FirstOrDefault(s => s.Registered &&
                string.Equals(s.Folder, path, StringComparison.OrdinalIgnoreCase));
        }

        static string Galaxy()
        {
            foreach (var view in new[] { RegistryView.Registry32, RegistryView.Registry64 })
            {
                try
                {
                    using (var machine = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, view))
                    using (var key = machine.OpenSubKey(@"Software\GOG.com\GalaxyClient\paths"))
                    {
                        if (key?.GetValue("client") is string client)
                        {
                            string path = Path.Combine(Local(client), "GalaxyClient.exe");
                            if (File.Exists(path)) return path;
                        }
                    }
                }
                catch (Exception ex) when (Unavailable(ex)) { }
            }
            throw new InvalidOperationException("GOG Galaxy was not found. Open the game directly or install Galaxy and import this game.");
        }

        internal ProcessStartInfo Request()
        {
            if (!Registered || At(Folder)?.Store != Store)
                throw new InvalidOperationException("The registered installation changed. Reopen the launcher from the correct game folder.");
            if (Store == "Steam")
                return new ProcessStartInfo("steam://run/" + SteamId) { UseShellExecute = true };
            string client = Galaxy();
            string root = Path.GetDirectoryName(Folder);
            return new ProcessStartInfo(client, "/command=runGame /gameId=" + GogId + " /path=\"" + root + "\"")
            { UseShellExecute = false, WorkingDirectory = Path.GetDirectoryName(client) };
        }

        const string SteamId = "3067130";
        const string GogId = "1649380437";
        static bool Unavailable(Exception e) => e is IOException || e is UnauthorizedAccessException ||
            e is SecurityException || e is System.ComponentModel.Win32Exception || e is ArgumentException || e is NotSupportedException;

        internal static string Local(string raw)
        {
            string path = (raw ?? "").Trim().Trim('"').Replace('/', '\\');
            if (path.Length < 3 || !Regex.IsMatch(path, @"^[A-Za-z]:\\") || path.IndexOf('"') >= 0 || path.IndexOf(':', 2) >= 0)
                throw new ArgumentException("Choose a local folder on a drive, or the Windows DARK.EXE.");
            string full = Path.GetFullPath(path);
            DriveType drive = new DriveInfo(full.Substring(0, 3)).DriveType;
            if (drive != DriveType.Fixed && drive != DriveType.Removable)
                throw new ArgumentException("Choose a local installation. This drive is unavailable or not local.");
            return full.Length == 3 ? full : full.TrimEnd('\\');
        }

        // Accept current VDF path entries and legacy numeric library entries.
        static IEnumerable<string> Values(string file, string keys)
        {
            var values = new List<string>();
            try
            {
                if (!File.Exists(file) || new FileInfo(file).Length > 4 * 1024 * 1024) return values;
                var re = new Regex("^\\s*\"(?:" + keys + ")\"\\s*\"([^\"\\r\\n]+)\"\\s*(?://.*)?$",
                    RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);
                foreach (string line in File.ReadLines(file, Encoding.UTF8))
                {
                    var m = re.Match(line);
                    if (m.Success) values.Add(m.Groups[1].Value.Replace(@"\\", @"\"));
                }
            }
            catch (Exception e) when (Unavailable(e)) { }
            return values;
        }

        public static List<Storefront> Find(IEnumerable<string> steamRoots, IEnumerable<string> gogRoots, IEnumerable<string> steamGames)
        {
            var set = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            var results = new List<Storefront>();
            void Add(string store, string path, bool registered = true)
            {
                if (string.IsNullOrWhiteSpace(path)) return;
                try { path = Local(path); } catch (Exception e) when (Unavailable(e)) { return; }
                string folder = File.Exists(Path.Combine(path, @"Windows\DARK.EXE")) ? Path.Combine(path, "Windows") : path;
                if (set.Add(folder) && Directory.Exists(folder) &&
                    (File.Exists(Path.Combine(folder, "DARK.EXE")) || File.Exists(Path.Combine(folder, @"DOS\DARK.EXE"))))
                    results.Add(new Storefront(store, folder, registered));
            }
            var libraries = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            void LibraryRoot(string raw)
            {
                try { libraries.Add(Local(raw)); } catch (Exception e) when (Unavailable(e)) { }
            }
            foreach (string root in steamRoots.Distinct(StringComparer.OrdinalIgnoreCase))
            {
                try
                {
                    string path = Local(root);
                    LibraryRoot(path);
                    foreach (string v in Values(Path.Combine(path, @"steamapps\libraryfolders.vdf"), @"path|[0-9]+"))
                        if (v.Length >= 3 && v[1] == ':') LibraryRoot(v);
                }
                catch (Exception e) when (Unavailable(e)) { }
            }
            foreach (string library in libraries)
            {
                string apps = Path.Combine(library, "steamapps");
                string manifest = Path.Combine(apps, "appmanifest_" + SteamId + ".acf");
                if (!Values(manifest, "appid").Contains(SteamId)) continue;
                foreach (string name in Values(manifest, "installdir"))
                {
                    if (name.Length > 0 && name != "." && name != ".." && name.IndexOfAny(Path.GetInvalidFileNameChars()) < 0)
                        Add("Steam", Path.Combine(apps, "common", name));
                }
            }
            foreach (string game in steamGames) Add("Steam", game, false);
            foreach (string game in gogRoots) Add("GOG", game, File.Exists(Path.Combine(game, "goggame-" + GogId + ".info")));
            return results;
        }

        static List<Storefront> Scan()
        {
            var steam = new List<string>();
            var gog = new List<string>();
            var alternate = new List<string>();
            var direct = new List<string>();
            foreach (var hive in new[] { RegistryHive.CurrentUser, RegistryHive.LocalMachine })
            foreach (var view in new[] { RegistryView.Registry32, RegistryView.Registry64 })
            {
                try
                {
                    using (var reg = RegistryKey.OpenBaseKey(hive, view))
                    {
                        void Read(string path, Action<RegistryKey> action)
                        {
                            try { using (var k = reg.OpenSubKey(path)) if (k != null) action(k); }
                            catch (Exception e) when (Unavailable(e)) { }
                        }
                        Read(@"Software\Valve\Steam", k =>
                        {
                            foreach (string name in new[] { "SteamPath", "InstallPath" })
                                if (k.GetValue(name) is string s) steam.Add(s);
                        });
                        Read(@"Software\GOG.com\Games\" + GogId, k =>
                        {
                            if (k.GetValue("path") is string s) gog.Add(s);
                        });
                        string uninstall = @"Software\Microsoft\Windows\CurrentVersion\Uninstall\";
                        Read(uninstall + GogId + "_is1", k => { if (k.GetValue("InstallLocation") is string s) alternate.Add(s); });
                        Read(uninstall + "Steam App " + SteamId, k => { if (k.GetValue("InstallLocation") is string s) direct.Add(s); });
                        // Earlier GOG releases can use a different product number.
                        string games = @"Software\GOG.com\Games\";
                        Read(games, k =>
                        {
                            foreach (string sub in k.GetSubKeyNames())
                                if (sub != GogId) Read(games + sub, app =>
                                {
                                    if (app.GetValue("gameName") is string n && Regex.IsMatch(n, @"\bPrivateer\s+(2|II)\b", RegexOptions.IgnoreCase)
                                        && app.GetValue("path") is string s) alternate.Add(s);
                                });
                        });
                    }
                }
                catch (Exception e) when (Unavailable(e)) { }
            }
            steam.Add(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86), "Steam"));
            var result = Find(steam, gog, direct);
            foreach (var other in Find(Array.Empty<string>(), alternate, Array.Empty<string>()))
                if (!result.Any(s => s.Folder.Equals(other.Folder, StringComparison.OrdinalIgnoreCase)))
                    result.Add(new Storefront(other.Store, other.Folder, false));
            return result;
        }
    }
}
