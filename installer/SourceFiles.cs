using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using P2Launcher;

namespace P2Setup
{
    // Only the Windows game, its media and its local player files belong in a new copy.
    // Do not walk the whole store library or copy other patches, logs, backups or mods.
    internal sealed class SourceFiles
    {
        internal readonly SortedDictionary<string, FileInfo> Files =
            new SortedDictionary<string, FileInfo>(StringComparer.OrdinalIgnoreCase);
        readonly string root;
        readonly string movies;
        internal readonly long Bytes;
        internal int MovieCount { get; private set; }

        internal static void Plain(string path)
        {
            if ((File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0)
                throw new IOException("Choose a folder without links or junctions. " + path);
        }

        internal static void CheckParents(string path)
        {
            for (var dir = new DirectoryInfo(path); dir != null; dir = dir.Parent)
                if (dir.Exists) Plain(dir.FullName);
        }

        FileInfo Add(string name)
        {
            var f = new FileInfo(Path.Combine(root, name));
            if (!f.Exists || f.Length == 0) throw new IOException("Missing or empty " + name + ". Repair the game in its store.");
            Plain(f.FullName);
            Files.Add(name, f);
            return f;
        }

        void Optional(string name)
        {
            if (File.Exists(Path.Combine(root, name))) Add(name);
        }

        void Folder(string relative, string pattern)
        {
            string path = Path.Combine(root, relative);
            if (!Directory.Exists(path)) return;
            CheckParents(path);
            foreach (string file in Directory.EnumerateFiles(path, pattern))
                if (Path.GetExtension(file).Equals(pattern.Substring(1), StringComparison.OrdinalIgnoreCase))
                    Add(Path.Combine(relative, Path.GetFileName(file)));
        }

        static readonly string[] Collections = {
            "Master_FMVs_Upscaled", "Master_FMVs_Source", "Original_FMVs", "Directors_Cut_FMVs"
        };

        internal SourceFiles(string folder)
        {
            root = folder;
            CheckParents(root);
            Add("DARK.EXE");
            Add("DARK.CFG");
            Add("CD.DAT");
            Add("p2_dark_en.ini");
            var ini = new Game(folder).MainIni;
            movies = Game.Read(ini, "MOVIES", "PATH", "").Replace('/', '\\').TrimEnd('\\');
            if (!Collections.Contains(movies, StringComparer.OrdinalIgnoreCase) ||
                !Game.Read(ini, "MOVIES", "EXT", "mp4").Equals("mp4", StringComparison.OrdinalIgnoreCase))
                throw new IOException("Select a standard 30th Anniversary movie collection in p2_dark_en.ini first.");
            if (!Directory.Exists(Path.Combine(root, movies)))
                throw new IOException("Missing movie folder " + movies + ". Repair the game in its store.");

            foreach (string file in new[] { "MSS32.dll", "libvlc.dll", "libvlccore.dll" })
                RequireLibrary(file);
            foreach (string name in new[] { "WAIL32.dll", "p2den.dll" })
                if (File.Exists(Path.Combine(root, name))) RequireLibrary(name);

            for (int i = 0; i < 10; ++i)
            {
                string name = "GAME" + i.ToString("00") + ".IFF";
                FileInfo slot = Add(name);
                if (slot.Length > 1024 * 1024) throw new IOException("Invalid save file " + name + ".");
                var data = File.ReadAllBytes(slot.FullName);
                if (!data.SequenceEqual(Encoding.ASCII.GetBytes("FORM\0\0\0\u0012SAVENAME\0\0\0\u0006EMPTY\0")) &&
                    SaveList.FindFault(data) != "")
                    throw new IOException("Damaged save slot " + name + ". Keep a backup and repair the slot before copying.");
            }

            var sets = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            foreach (string set in Collections)
            {
                if (!Directory.Exists(Path.Combine(root, set))) continue;
                Plain(Path.Combine(root, set));
                sets.Add(set);
                Optional(Path.Combine(set, "movies.ini"));
                Folder(set, "*.srt");
            }
            using (var stream = typeof(SourceFiles).Assembly.GetManifestResourceStream("Privateer2.WindowsFiles"))
            using (var list = new StreamReader(stream))
            {
                string row;
                while ((row = list.ReadLine()) != null)
                {
                    int split = row.IndexOf(' ');
                    string expected = row.Substring(0, split), name = row.Substring(split + 1);
                    if (expected == "PE32") RequireLibrary(name);
                    else if (expected.Length == 64)
                    {
                        using (var input = Add(name).OpenRead())
                            if (Package.Sha(input) != expected)
                                throw new IOException("Game data differs in " + name + ". Check the original Windows game files.");
                    }
                    else if (sets.Contains(Path.GetDirectoryName(name)))
                    {
                        if (Add(name).Length != long.Parse(expected, System.Globalization.CultureInfo.InvariantCulture))
                            throw new IOException("Incomplete or different movie " + name + ". Repair the game in its store.");
                        ++MovieCount;
                    }
                }
            }
            if (MovieCount == 0) throw new IOException("No complete movie collection was found.");
            foreach (string name in new[] { "icon1.ico", "logo.bmp", "NOTICE.txt", "p2_dark_en_readme.txt",
                "p2_dark_en_readme.md", "p2_dark_en_keys.dat", "p2_dark_en_ingame.ini" }) Optional(name);
            Folder("docs", "*.txt");
            Folder("controllers", "*.joy");
            Folder(@"controllers\presets", "*.joy");
            Bytes = Files.Values.Sum(f => f.Length);
        }

        void RequireLibrary(string name)
        {
            CheckParents(Path.GetDirectoryName(Path.Combine(root, name)));
            if (!Discovery.Library(Add(name).FullName))
                throw new IOException("Incompatible 32-bit library " + name + ". Repair the Windows game files.");
        }

        internal bool SameAs(SourceFiles previous) =>
            Files.Count == previous.Files.Count && Files.All(p =>
                previous.Files.TryGetValue(p.Key, out FileInfo old) &&
                p.Value.Length == old.Length && p.Value.LastWriteTimeUtc == old.LastWriteTimeUtc);
    }
}
