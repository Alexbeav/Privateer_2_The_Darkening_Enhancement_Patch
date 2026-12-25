using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Text;
using System.Web.Script.Serialization;

namespace P2Launcher
{
    public class Mod
    {
        public string FileName = "", Name = "", Version = "", Author = "", Description = "";
        /// <summary>Why the patch will skip this mod, or empty.</summary>
        public string Problem = "";
        public bool IsOn = true;
        public byte[] Preview;
        /// <summary>Lower case, starting with "files/".</summary>
        public HashSet<string> Files = new HashSet<string>();
        public List<string> Features = new List<string>();
    }

    /// <summary>The mods folder and mods.ini. The rules follow ModPack.cpp; the patch itself does the thorough checks.</summary>
    public class ModList
    {
        static readonly string[] KnownFeatures = { "navmap-3d", "strafe" };
        readonly Game game;
        /// <summary>In load order. The lower one wins.</summary>
        public readonly List<Mod> Mods = new List<Mod>();

        public ModList(Game game) { this.game = game; Load(); }

        public void Load()
        {
            Mods.Clear();
            if (!Directory.Exists(game.ModsFolder))
                return;
            var found = Directory.GetFiles(game.ModsFolder, "*.p2mod").Select(Path.GetFileName).OrderBy(f => f, StringComparer.OrdinalIgnoreCase).ToList();
            foreach (string text in File.Exists(game.ModsIni) ? File.ReadAllLines(game.ModsIni) : new string[0])
            {
                int equals = text.LastIndexOf('=');
                if (equals < 1 || text[0] == ';' || text[0] == '[')
                    continue;
                string name = text.Substring(0, equals).TrimEnd();
                string match = found.FirstOrDefault(f => f.Equals(name, StringComparison.OrdinalIgnoreCase));
                if (match == null)
                    continue;
                found.Remove(match);
                Mods.Add(Read(match, text.Substring(equals + 1).Trim() != "0"));
            }
            Mods.AddRange(found.Select(f => Read(f, true)));
        }

        Mod Read(string file, bool isOn)
        {
            Mod mod = Read(Path.Combine(game.ModsFolder, file));
            mod.IsOn = isOn;
            return mod;
        }

        public static Mod Read(string path)
        {
            var mod = new Mod { FileName = Path.GetFileName(path), Name = Path.GetFileNameWithoutExtension(path) };
            try
            {
                using (ZipArchive zip = ZipFile.OpenRead(path))
                {
                    Dictionary<string, object> info = null;
                    foreach (ZipArchiveEntry entry in zip.Entries)
                    {
                        string name = entry.FullName.Replace('\\', '/').ToLowerInvariant();
                        if (name.StartsWith("files/") && !name.EndsWith("/"))
                            mod.Files.Add(name);
                        else if (name == "mod.json" && entry.Length < 1 << 20)
                            info = new JavaScriptSerializer().DeserializeObject(Encoding.UTF8.GetString(Bytes(entry)).TrimStart('\uFEFF')) as Dictionary<string, object>;
                        else if (name == "preview.png" && entry.Length < 8 << 20)
                            mod.Preview = Bytes(entry);
                    }
                    if (info == null)
                    {
                        mod.Problem = "It has no mod.json, so it is not a mod for this patch.";
                        return mod;
                    }
                    string text(string key) => info.TryGetValue(key, out object value) && value != null ? Convert.ToString(value, System.Globalization.CultureInfo.InvariantCulture) : "";
                    if (text("name") != "")
                        mod.Name = text("name");
                    mod.Version = text("version");
                    mod.Author = text("author");
                    mod.Description = text("description");
                    if (info.TryGetValue("features", out object features) && features is object[] list)
                        mod.Features.AddRange(list.OfType<string>());
                    string unknown = mod.Features.FirstOrDefault(f => !KnownFeatures.Contains(f));
                    if (text("format") != "1")
                        mod.Problem = "It uses a newer mod format than this patch reads.";
                    else if (info.ContainsKey("game") && !text("game").Equals("privateer2", StringComparison.OrdinalIgnoreCase))
                        mod.Problem = "It is for another game: " + text("game") + ".";
                    else if (unknown != null)
                        mod.Problem = "It needs a feature this patch does not have: " + unknown + ".";
                }
            }
            catch (Exception error) when (error is IOException || error is InvalidDataException || error is ArgumentException || error is InvalidOperationException || error is UnauthorizedAccessException)
            {
                mod.Problem = "The file is damaged or cannot be read.";
            }
            return mod;
        }

        static byte[] Bytes(ZipArchiveEntry entry)
        {
            using (Stream from = entry.Open())
            using (var to = new MemoryStream())
            {
                from.CopyTo(to);
                return to.ToArray();
            }
        }

        public void Save()
        {
            Directory.CreateDirectory(Path.GetDirectoryName(game.ModsIni));
            var text = new List<string> { "; One line per mod: file name=1 is on, =0 is off. Lower in the list wins.", "[mods]" };
            text.AddRange(Mods.Select(m => m.FileName + "=" + (m.IsOn ? "1" : "0")));
            File.WriteAllLines(game.ModsIni, text, new UTF8Encoding(false));
        }

        public void Move(Mod mod, int by)
        {
            int from = Mods.IndexOf(mod), to = from + by;
            if (from < 0 || to < 0 || to >= Mods.Count)
                return;
            Mods.RemoveAt(from);
            Mods.Insert(to, mod);
            Save();
        }

        /// <summary>Copies a mod into the mods folder, on and last in the list.</summary>
        public void Add(string path)
        {
            Directory.CreateDirectory(game.ModsFolder);
            string target = Path.Combine(game.ModsFolder, Path.GetFileName(path));
            if (!Path.GetFullPath(path).Equals(Path.GetFullPath(target), StringComparison.OrdinalIgnoreCase))
                File.Copy(path, target, true);
            Load();
            Save();
        }

        /// <summary>What a mod does to the ones above it, and the ones below to it.</summary>
        public string Clashes(Mod mod)
        {
            if (!mod.IsOn || mod.Problem != "")
                return "";
            var text = new List<string>();
            int at = Mods.IndexOf(mod);
            for (int i = 0; i < Mods.Count; i++)
            {
                Mod other = Mods[i];
                if (i == at || !other.IsOn || other.Problem != "")
                    continue;
                int same = mod.Files.Count(other.Files.Contains);
                if (same > 0)
                    text.Add(string.Format(i < at ? "Replaces {0} of the {1} files of {2}." : "{0} of its {3} files are replaced by {2}.", same, other.Files.Count, other.Name, mod.Files.Count));
            }
            return string.Join(" ", text);
        }
    }
}
