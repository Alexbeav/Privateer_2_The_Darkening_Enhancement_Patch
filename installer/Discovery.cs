using Microsoft.Win32;
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Security;
using System.Text;
using System.Text.RegularExpressions;

namespace P2Setup
{
    // Discovery reads only the two storefronts' metadata and recognised files in a game folder.
    // These are candidates, not authorisation to install. Setup.ps1 always checks again.
    public sealed class Copy
    {
        public string Store { get; internal set; }
        public string Folder { get; internal set; }
        public string Version { get; internal set; }
        public string Message { get; internal set; }
        public bool Supported { get; internal set; }
        public bool CanRestore { get; internal set; }
        public bool CanInstall { get; internal set; }
        public string Heading => Store + (string.IsNullOrEmpty(Version) ? "" : "    ·    " + Version);
        public string Badge => CanRestore ? "Backup found" : CanInstall ? "Compatible" : "Check files";
    }

    public static class Discovery
    {
        const string SteamId = "3067130";
        const string GogId = "1649380437";
        const string ExeHash = "8ea24cf9b6a78d377f9c0300aa077b75f49298dc0d57895c042e149dff3b7b08";
        const string DosHash = "3049cbc29ff5edc4171ad9bd45d93e5849b3951c3e0646cfc999171a0facf386";
        static readonly string[] Runtimes = { "MSS32.dll", "libvlc.dll", "libvlccore.dll",
            @"plugins\codec\libavcodec_plugin.dll", @"plugins\demux\libmp4_plugin.dll" };

        static bool Unavailable(Exception e) => e is IOException || e is UnauthorizedAccessException ||
            e is SecurityException || e is System.ComponentModel.Win32Exception || e is ArgumentException || e is NotSupportedException;

        static string Local(string raw)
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

        static bool Library(string file)
        {
            using (var b = new BinaryReader(File.Open(file, FileMode.Open, FileAccess.Read, FileShare.ReadWrite)))
            {
                if (b.BaseStream.Length < 64 || b.ReadUInt16() != 0x5a4d) return false;
                b.BaseStream.Position = 60;
                int pe = b.ReadInt32();
                if (pe < 64 || pe > b.BaseStream.Length - 26) return false;
                b.BaseStream.Position = pe;
                if (b.ReadUInt32() != 0x4550 || b.ReadUInt16() != 0x14c) return false;
                b.BaseStream.Position = pe + 22;
                return (b.ReadUInt16() & 0x2000) != 0 && b.ReadUInt16() == 0x10b;
            }
        }

        public static Copy Check(string input, string store = "Selected folder")
        {
            var c = new Copy { Store = store, Folder = input, Message = "Choose the game folder or its Windows subfolder." };
            try
            {
                string folder = Local(input);
                if (string.Equals(Path.GetFileName(folder), "DARK.EXE", StringComparison.OrdinalIgnoreCase))
                    folder = Path.GetDirectoryName(folder);
                else if (File.Exists(Path.Combine(folder, @"Windows\DARK.EXE")))
                    folder = Path.Combine(folder, "Windows");
                c.Folder = folder;
                if (folder.Length <= 3 || !Directory.Exists(folder)) return c;
                string exe = Path.Combine(folder, "DARK.EXE");
                if (!File.Exists(exe))
                {
                    c.Message = File.Exists(Path.Combine(folder, @"DOS\DARK.EXE"))
                        ? "Only a DOS copy was found. Choose an English Windows installation."
                        : "No DARK.EXE found. Choose the game folder or its Windows subfolder.";
                    return c;
                }
                string id;
                using (var f = File.OpenRead(exe)) id = Package.Sha(f);
                if (id != ExeHash)
                {
                    c.Message = id == DosHash ? "This is the DOS version. Choose the Windows folder instead."
                        : "Unrecognised DARK.EXE. Choose a supported, unmodified English Windows copy.";
                    return c;
                }
                c.Supported = true;
                string backup = Path.Combine(folder, Package.Backup);
                c.CanRestore = Directory.Exists(backup);
                string dll = Path.Combine(folder, "p2den.dll");
                if (File.Exists(dll))
                {
                    var v = FileVersionInfo.GetVersionInfo(dll);
                    c.Version = "Patch " + new Version(v.FileMajorPart, v.FileMinorPart, v.FileBuildPart, v.FilePrivatePart);
                }
                if (c.CanRestore)
                {
                    c.Message = "A backup already exists. You can restore the previous files. If you already restored them, keep the backup under a different name before reinstalling.";
                    return c;
                }
                if (File.Exists(backup))
                {
                    c.Message = "A file occupies the backup location. Keep it elsewhere before installing.";
                    return c;
                }
                foreach (string name in Runtimes)
                {
                    string path = Path.Combine(folder, name);
                    if (File.Exists(path) && Library(path)) continue;
                    c.Message = "Missing or incompatible " + name + ". Repair the game or install the upstream 0.5.1 files for your edition.";
                    return c;
                }
                c.CanInstall = true;
                c.Message = "Windows game and 32-bit media libraries found. Close the game and launcher before installing.";
            }
            catch (Exception ex) when (Unavailable(ex))
            {
                c.CanInstall = false;
                c.Message = "Could not read the installation. " + ex.Message;
            }
            return c;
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

        public static List<Copy> Find(IEnumerable<string> steamRoots, IEnumerable<string> gogRoots, IEnumerable<string> steamGames)
        {
            var set = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            var results = new List<Copy>();
            void Add(string store, string path)
            {
                if (string.IsNullOrWhiteSpace(path)) return;
                try { path = Local(path); } catch (Exception e) when (Unavailable(e)) { return; }
                var copy = Check(path, store);
                if (!set.Contains(copy.Folder) && Directory.Exists(copy.Folder) &&
                    (File.Exists(Path.Combine(copy.Folder, "DARK.EXE")) || File.Exists(Path.Combine(copy.Folder, @"DOS\DARK.EXE"))))
                {
                    set.Add(copy.Folder);
                    results.Add(copy);
                }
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
            foreach (string game in steamGames) Add("Steam", game);
            foreach (string game in gogRoots) Add("GOG", game);
            return results;
        }

        public static List<Copy> Scan()
        {
            var steam = new List<string>();
            var gog = new List<string>();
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
                        Read(uninstall + GogId + "_is1", k => { if (k.GetValue("InstallLocation") is string s) gog.Add(s); });
                        Read(uninstall + "Steam App " + SteamId, k => { if (k.GetValue("InstallLocation") is string s) direct.Add(s); });
                        // Earlier GOG releases can use a different product number.
                        string games = @"Software\GOG.com\Games\";
                        Read(games, k =>
                        {
                            foreach (string sub in k.GetSubKeyNames())
                                if (sub != GogId) Read(games + sub, app =>
                                {
                                    if (app.GetValue("gameName") is string n && Regex.IsMatch(n, @"\bPrivateer\s+(2|II)\b", RegexOptions.IgnoreCase)
                                        && app.GetValue("path") is string s) gog.Add(s);
                                });
                        });
                    }
                }
                catch (Exception e) when (Unavailable(e)) { }
            }
            steam.Add(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86), "Steam"));
            return Find(steam, gog, direct);
        }
    }
}
