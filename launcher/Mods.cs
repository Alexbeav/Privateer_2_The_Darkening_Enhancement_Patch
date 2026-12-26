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
        public string FileName = "", Name = "", Version = "", Author = "", Description = "", Id = "";
        /// <summary>What the author calls it: a type such as UI, Ships or Graphics, and any tags.</summary>
        public string Type = "";
        public List<string> Tags = new List<string>();
        /// <summary>Only one mod of a group can be on.</summary>
        public string Group = "";
        /// <summary>The ids of mods it cannot be on with.</summary>
        public List<string> Conflicts = new List<string>();
        /// <summary>Why the patch will skip this mod, or empty.</summary>
        public string Problem = "";
        public bool IsOn = true;
        /// <summary>False for a mod which is off, until the list is shown: only its name is known.</summary>
        public bool IsRead;
        /// <summary>Lower case, starting with "files/".</summary>
        public HashSet<string> Files = new HashSet<string>();
        public List<string> Features = new List<string>();
    }

    /// <summary>The mods folder and mods.ini. The rules follow ModPack.cpp; only the patch itself checks what is in the game files.</summary>
    public class ModList
    {
        static readonly string[] KnownFeatures = { "navmap-3d", "strafe", "hud" };
        static readonly string[] Programs = { "exe", "dll", "com", "bat", "cmd", "ps1", "vbs", "vbe", "js", "jse", "wsf", "scr", "msi", "lnk", "hta", "pif", "cpl", "sys" };
        const long MaxFile = 256L << 20, MaxUnpacked = 256L << 20;
        const int MaxEntries = 4096, MaxMods = 256, MaxInfo = 64 << 10, MaxPicture = 32 << 20, MaxPreview = 4 << 20, MaxIni = 1 << 20;
        /// <summary>mods.ini is there but cannot be read. As in the patch all mods are off then, and it is not written over.</summary>
        public bool IsUnreadable { get; private set; }
        readonly Game game;
        /// <summary>In load order. The lower one wins.</summary>
        public readonly List<Mod> Mods = new List<Mod>();

        public ModList(Game game) { this.game = game; Load(); }

        /// <summary>The patch's order for names, as _wcsicmp has it: A to Z count as small letters.</summary>
        class NameOrder : IComparer<string>
        {
            static string Small(string name) => new string(name.Select(c => c >= 'A' && c <= 'Z' ? (char)(c + 32) : c).ToArray());
            public int Compare(string a, string b) => string.CompareOrdinal(Small(a), Small(b));
        }

        /// <param name="readAll">Also open the mods which are off.</param>
        public void Load(bool readAll = false)
        {
            Mods.Clear();
            IsUnreadable = false;
            if (!Directory.Exists(game.ModsFolder))
                return;
            // Windows also finds "a.p2mod2" for this pattern.
            var found = Directory.GetFiles(game.ModsFolder, "*.p2mod").Where(f => f.EndsWith(".p2mod", StringComparison.OrdinalIgnoreCase)).Select(Path.GetFileName).OrderBy(f => f, new NameOrder()).Take(MaxMods).ToList();
            string[] lines = new string[0];
            try
            {
                if (File.Exists(game.ModsIni))
                    lines = new FileInfo(game.ModsIni).Length <= MaxIni ? File.ReadAllLines(game.ModsIni) : throw new IOException();
                else if (Directory.Exists(game.ModsIni))
                    throw new IOException();
            }
            catch (Exception error) when (error is IOException || error is UnauthorizedAccessException)
            {
                IsUnreadable = true;
            }
            foreach (string text in lines)
            {
                // A comment or a [title] is no mod's name, but a mod's name may start with ; or [ too.
                int equals = text.LastIndexOf('=');
                if (equals < 1)
                    continue;
                string name = text.Substring(0, equals).TrimEnd(' ', '\t');
                string match = found.FirstOrDefault(f => f.Equals(name, StringComparison.OrdinalIgnoreCase));
                if (match == null)
                    continue;
                found.Remove(match);
                Mods.Add(Open(match, IsNumberOn(text.Substring(equals + 1)), readAll));
            }
            Mods.AddRange(found.Select(f => Open(f, !IsUnreadable, readAll)));
            // As the patch does it: the lower one stays.
            for (int i = Mods.Count - 1; i >= 0; i--)
                if (Mods[i].IsOn)
                    TurnOffRivals(Mods[i], i);
        }

        /// <summary>As atoi in the patch: "1", " 1 " and "2x" are on; "0", "" and "on" are off.</summary>
        static bool IsNumberOn(string text)
        {
            text = text.TrimStart(' ', '\t').TrimStart('+', '-');
            return text.TakeWhile(c => c >= '0' && c <= '9').Any(c => c != '0');
        }

        static bool CannotJoin(Mod a, Mod b)
        {
            bool names(Mod from, Mod to) => to.Id != "" && from.Conflicts.Contains(to.Id, StringComparer.OrdinalIgnoreCase);
            return (a.Group != "" && a.Group.Equals(b.Group, StringComparison.OrdinalIgnoreCase)) || names(a, b) || names(b, a);
        }

        /// <summary>Switches off the mods which cannot be on together with this one, and returns them.</summary>
        public List<Mod> TurnOffRivals(Mod mod, int before = int.MaxValue)
        {
            var off = new List<Mod>();
            if (mod.Problem == "")
                off = Mods.Where((m, i) => i < before && m != mod && m.IsOn && m.Problem == "" && CannotJoin(mod, m)).ToList();
            off.ForEach(m => m.IsOn = false);
            return off;
        }

        Mod Open(string file, bool isOn, bool readAll)
        {
            string path = Path.Combine(game.ModsFolder, file);
            Mod mod = isOn || readAll ? Read(path, game) : new Mod { FileName = file, Name = Path.GetFileNameWithoutExtension(file) };
            mod.IsOn = isOn;
            return mod;
        }

        /// <summary>Says why a mod file cannot be used under "Problem". With "all", every file in it is unpacked and looked at too.</summary>
        public static Mod Read(string path, Game game, bool all = false)
        {
            var mod = new Mod { FileName = Path.GetFileName(path), Name = Path.GetFileNameWithoutExtension(path), IsRead = true };
            try
            {
                using (FileStream file = OpenZip(path))
                using (var zip = new ZipArchive(file, ZipArchiveMode.Read))
                    Read(zip, mod, game, all);
            }
            catch (InvalidDataException error)
            {
                mod.Problem = error.Data.Contains("P2") ? error.Message : "The file is damaged or cannot be read.";
            }
            catch (Exception error) when (error is IOException || error is ArgumentException || error is InvalidOperationException || error is UnauthorizedAccessException || error is NotSupportedException)
            {
                mod.Problem = "The file is damaged or cannot be read.";
            }
            return mod;
        }

        static InvalidDataException Wrong(string why)
        {
            var error = new InvalidDataException(why);
            error.Data["P2"] = true;
            return error;
        }

        /// <summary>Looks at the size of the list of files before .NET reads all of it into memory.</summary>
        static FileStream OpenZip(string path)
        {
            var file = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read);
            try
            {
                if (file.Length > MaxFile)
                    throw Wrong("The file is too large.");
                var end = new byte[(int)Math.Min(file.Length, 22 + 65535)];
                file.Seek(-end.Length, SeekOrigin.End);
                for (int n = 0, got; n < end.Length; n += got)
                    if ((got = file.Read(end, n, end.Length - n)) == 0)
                        throw new IOException();
                int at = end.Length - 22;
                while (at >= 0 && BitConverter.ToUInt32(end, at) != 0x06054B50)
                    at--;
                if (at < 0)
                    throw Wrong("The file is damaged or cannot be read.");
                if (BitConverter.ToUInt16(end, at + 10) > MaxEntries || BitConverter.ToUInt32(end, at + 12) > MaxEntries * 1024u)
                    throw Wrong("It holds too many files.");
                file.Position = 0;
                return file;
            }
            catch
            {
                file.Dispose();
                throw;
            }
        }

        static void Read(ZipArchive zip, Mod mod, Game game, bool all)
        {
            Dictionary<string, object> info = null;
            var names = new HashSet<string>();
            long unpacked = 0;
            string wrong = "";
            if (zip.Entries.Count > MaxEntries)
                throw Wrong("It holds too many files.");
            foreach (ZipArchiveEntry entry in zip.Entries)
            {
                string name = Small(entry.FullName);
                if (!names.Add(name))
                    throw Wrong(Short(name) + " is in the mod twice.");
                if (entry.Length > MaxUnpacked || (unpacked += entry.Length) > MaxUnpacked)
                    throw Wrong("It unpacks to too much data.");
                if (name == "mod.json")
                    info = new JavaScriptSerializer { MaxJsonLength = MaxInfo, RecursionLimit = 17 }.DeserializeObject(Encoding.UTF8.GetString(Bytes(entry, MaxInfo)).TrimStart('\uFEFF')) as Dictionary<string, object>;
                if (wrong != "" || name.EndsWith("/"))
                    continue;
                if (Programs.Contains(Extension(name)))
                    wrong = "It contains a program or script: " + Short(name) + ".";
                else if (name.StartsWith("files/"))
                {
                    mod.Files.Add(name);
                    string why = WrongName(name.Substring(6), entry.Length, game);
                    if (why != "")
                        wrong = Short(name) + " " + why;
                }
            }
            if (info == null)
                throw Wrong("It has no mod.json, so it is not a mod for this patch.");
            string text(string key) => info.TryGetValue(key, out object value) && value != null ? Convert.ToString(value, System.Globalization.CultureInfo.InvariantCulture) : "";
            // "tags" is a list, or one word. "tag" means the same.
            IEnumerable<string> words(string key) => !info.TryGetValue(key, out object value) ? new string[0] : value is object[] many ? many.OfType<string>() : new[] { text(key) };
            if (text("name") != "")
                mod.Name = Short(text("name"));
            mod.Version = Short(text("version"));
            mod.Author = Short(text("author"));
            mod.Description = Short(text("description"), 600);
            mod.Id = text("id");
            mod.Type = Short(text("type").Trim());
            mod.Group = text("group");
            mod.Tags.AddRange(words("tags").Concat(words("tag")).Select(t => Short(t.Trim())).Where(t => t != "").Distinct(StringComparer.OrdinalIgnoreCase).Take(12));
            mod.Conflicts.AddRange(words("conflicts"));
            if (info.TryGetValue("features", out object features) && features is object[] list)
                mod.Features.AddRange(list.OfType<string>());
            string unknown = mod.Features.FirstOrDefault(f => !KnownFeatures.Contains(f));
            if (text("name") == "")
                mod.Problem = "Its mod.json has no name.";
            else if (text("format") != "1")
                mod.Problem = "It uses a mod format which this patch does not read.";
            else if (game != null && VersionNumber(text("needs_patch")) > game.PatchVersion)
                mod.Problem = "It needs patch version " + Short(text("needs_patch")) + ".";
            else if (info.ContainsKey("game") && !text("game").Equals("privateer2", StringComparison.OrdinalIgnoreCase))
                mod.Problem = "It is for another game: " + Short(text("game")) + ".";
            else if (unknown != null)
                mod.Problem = "It needs a feature this patch does not have: " + Short(unknown) + ".";
            else
                mod.Problem = wrong;
            if (!all || mod.Problem != "")
                return;
            foreach (ZipArchiveEntry entry in zip.Entries.Where(e => mod.Files.Contains(Small(e.FullName))))
            {
                string name = Small(entry.FullName);
                byte[] data = Bytes(entry, MaxUnpacked);
                if (Extension(name) == "png" ? !IsPicture(data, 2048) : !IsGameFile(data))
                    throw Wrong(Short(name) + (Extension(name) == "png" ? " is not a PNG picture of at most 2048 x 2048." : " is not a valid game file."));
            }
        }

        static string Small(string name) => new string(name.Select(c => c >= 'A' && c <= 'Z' ? (char)(c + 32) : c).ToArray());
        static string Extension(string name) => name.Substring(name.LastIndexOf('.') + 1);
        static string Short(string text, int most = 80)
        {
            text = new string(text.Take(most).Select(c => char.IsControl(c) ? ' ' : c).ToArray()) + (text.Length > most ? "..." : "");
            return text;
        }

        /// <summary>"1.2.3.4" as 1002003004, as the patch does it.</summary>
        public static long VersionNumber(string text)
        {
            var part = new long[4];
            int at = 0;
            foreach (char c in text)
            {
                if (c == '.' && at < 3)
                    at++;
                else if (c >= '0' && c <= '9')
                    part[at] = Math.Min(part[at] * 10 + (c - '0'), 999);
                else
                    break;
            }
            return ((part[0] * 1000 + part[1]) * 1000 + part[2]) * 1000 + part[3];
        }

        static bool IsPlain(string name) => name != "" && name.Length <= 63 && name[0] != '.' && !name.EndsWith(".") && !name.Contains("..") &&
            name.All(c => (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.');

        /// <summary>Why the patch does not take a file with this name, or empty. "path" is what follows "files/".</summary>
        static string WrongName(string path, long size, Game game)
        {
            int slash = path.IndexOf('/');
            string file = slash < 0 ? path : path.Substring(0, slash), member = slash < 0 ? "" : path.Substring(slash + 1);
            bool any = game != null && Game.Read(game.MainIni, "MODS", "ALLOW_UNCHECKED_FILES", "0") == "1";
            if (slash < 0)
            {
                if (!IsPlain(file) || !new[] { "iff", "big", "shp", "adp" }.Contains(Extension(file)))
                    return "is not a kind of game file that mods may replace.";
                if (file.Length == 10 && file.StartsWith("game") && char.IsDigit(file[4]) && char.IsDigit(file[5]))
                    return "is a saved game.";
                if (game != null && !File.Exists(Path.Combine(game.Folder, file)))
                    return "does not match any game file.";
                return any || file == "spacegeo.iff" || file == "spacetex.iff" ? "" : "is a kind of game file this patch cannot check, so it is not used.";
            }
            bool isPicture = file == "hd" || file == "planets";
            if (!IsPlain(file) || !IsPlain(member) || member.Length > 31 || Extension(member) != (isPicture ? "png" : "iff"))
                return "has a name that is not allowed.";
            int dot = member.IndexOf('.');
            if (isPicture && !new[] { ".color.png", ".normal.png", ".surface.png", ".glow.png" }.Contains(member.Substring(dot)))
                return "should end in .color.png, .normal.png, .surface.png or .glow.png.";
            if (isPicture ? dot > 11 : file == "spacetex" && member.Length - 4 > 11)
                return "has a name longer than 11 letters, the game's limit for textures.";
            if (isPicture)
                return size > MaxPicture ? "is larger than a picture may be." : "";
            if (game != null && !File.Exists(Path.Combine(game.Folder, file + ".iff")) && !File.Exists(Path.Combine(game.Folder, file + ".big")))
                return "does not match any game archive.";
            return any || file == "spacegeo" || file == "spacetex" ? "" : "is a kind of game file this patch cannot check, so it is not used.";
        }

        static uint Big(byte[] data, int at) => (uint)(data[at] << 24 | data[at + 1] << 16 | data[at + 2] << 8 | data[at + 3]);

        static bool IsPicture(byte[] data, uint most)
        {
            byte[] start = { 0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0, 0, 0, 13, 0x49, 0x48, 0x44, 0x52 };
            return data.Length >= 33 && start.SequenceEqual(data.Take(16)) && Big(data, 16) - 1 < most && Big(data, 20) - 1 < most;
        }

        static bool IsGameFile(byte[] data)
        {
            string start = data.Length < 12 ? "" : Encoding.ASCII.GetString(data, 0, 4);
            return start == "BIGF" || (start == "FORM" && Big(data, 4) <= data.Length - 8);
        }

        /// <summary>Unpacks a file. The size stated in the zip is not believed: it stops at "most", and has to be right.</summary>
        static byte[] Bytes(ZipArchiveEntry entry, long most)
        {
            if (entry.Length > most)
                throw Wrong(Short(entry.FullName) + " is too large.");
            var data = new byte[(int)entry.Length];
            using (Stream from = entry.Open())
            {
                int done = 0, got;
                while (done < data.Length && (got = from.Read(data, done, data.Length - done)) > 0)
                    done += got;
                if (done < data.Length || from.ReadByte() >= 0)
                    throw Wrong(Short(entry.FullName) + " is damaged.");
            }
            return data;
        }

        /// <summary>The mod's preview.png, or null. Read when it is shown and not kept.</summary>
        public byte[] Preview(Mod mod)
        {
            try
            {
                using (FileStream file = OpenZip(Path.Combine(game.ModsFolder, mod.FileName)))
                using (var zip = new ZipArchive(file, ZipArchiveMode.Read))
                {
                    ZipArchiveEntry entry = zip.Entries.FirstOrDefault(e => Small(e.FullName) == "preview.png");
                    byte[] data = entry == null ? null : Bytes(entry, MaxPreview);
                    return data != null && IsPicture(data, 2048) ? data : null;
                }
            }
            catch (Exception error) when (error is IOException || error is InvalidDataException || error is ArgumentException || error is InvalidOperationException || error is UnauthorizedAccessException || error is NotSupportedException)
            {
                return null;
            }
        }

        public void Save()
        {
            if (IsUnreadable)
                throw new IOException("mods.ini cannot be read, so it is not written over. All mods are off until it can be read or is deleted.");
            string folder = Path.GetDirectoryName(game.ModsIni), next = game.ModsIni + ".new";
            Directory.CreateDirectory(folder);
            var text = new List<string> { "; One line per mod: file name=1 is on, =0 is off. Lower in the list wins.", "[mods]" };
            text.AddRange(Mods.Select(m => m.FileName + "=" + (m.IsOn ? "1" : "0")));
            // Written in full first, so that a crash or a full disk leaves the old list.
            using (var file = new FileStream(next, FileMode.Create, FileAccess.Write))
            {
                byte[] data = new UTF8Encoding(false).GetBytes(string.Join("\r\n", text) + "\r\n");
                file.Write(data, 0, data.Length);
                file.Flush(true);
            }
            PutInPlace(next, game.ModsIni);
        }

        static void PutInPlace(string from, string to)
        {
            try
            {
                if (File.Exists(to))
                    File.Replace(from, to, null, true);
                else
                    File.Move(from, to);
            }
            catch
            {
                File.Delete(from);
                throw;
            }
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

        /// <summary>Copies a mod into the mods folder. A new one is on and last in the list. Returns the mods this switched off.
        /// One the patch cannot use is refused, and a mod with the same file name stays as it is.</summary>
        public List<Mod> Add(string path)
        {
            if (IsUnreadable)
                Save();     // says why not
            Directory.CreateDirectory(game.ModsFolder);
            string target = Path.Combine(game.ModsFolder, Path.GetFileName(path)), next = target + ".new";
            bool isThere = Path.GetFullPath(path).Equals(Path.GetFullPath(target), StringComparison.OrdinalIgnoreCase);
            if (!isThere)
            {
                if (new FileInfo(path).Length > MaxFile)
                    throw new IOException("The file is too large.");
                File.Copy(path, next, true);
                File.SetAttributes(next, FileAttributes.Normal);
            }
            // The copy is what is checked, as that is what will be used.
            Mod copy = Read(isThere ? target : next, game, true);
            if (copy.Problem != "")
            {
                if (!isThere)
                    File.Delete(next);
                throw new IOException(Path.GetFileName(path) + " was not added. " + copy.Problem);
            }
            if (!isThere)
                PutInPlace(next, target);
            var wereOn = Mods.Where(m => m.IsOn).Select(m => m.FileName).ToList();
            Load();
            Mod added = Mods.FirstOrDefault(m => m.FileName.Equals(Path.GetFileName(path), StringComparison.OrdinalIgnoreCase));
            if (added != null && added.IsOn)
                TurnOffRivals(added);
            Save();
            return Mods.Where(m => !m.IsOn && wereOn.Contains(m.FileName)).ToList();
        }

        /// <summary>Switches a mod on if all of it can be used, and its rivals off. Otherwise nothing changes, and "Problem" says why.</summary>
        public List<Mod> TurnOn(Mod mod)
        {
            mod.Problem = Read(Path.Combine(game.ModsFolder, mod.FileName), game, true).Problem;
            if (mod.Problem != "")
                return new List<Mod>();
            mod.IsOn = true;
            return TurnOffRivals(mod);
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
