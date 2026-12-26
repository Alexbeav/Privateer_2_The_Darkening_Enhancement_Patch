using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.RegularExpressions;

namespace P2Launcher
{
    /// <summary>One saved game, in a slot of the game or among the copies.</summary>
    public class SavedGame
    {
        /// <summary>0 to 9 for the game's own places, -1 for a copy.</summary>
        public int Slot = -1;
        public string Path = "", Name = "", Place = "", Ship = "", Rating = "";
        public DateTime Time;
        public int Credits, Kills;
        public bool IsKept;
        /// <summary>The slots which hold the same game, for a copy.</summary>
        public List<int> InSlots = new List<int>();
        public byte[] Data;
    }

    /// <summary>The game's ten slots and the copies of them. The patch makes the copies while playing; the rules follow Mod_Saves.cpp.</summary>
    public class SaveList
    {
        public const int MaxCopies = 50, MaxKept = 40, SlotCount = 10;
        const int MaxFile = 4 << 20;
        static readonly Regex CopyName = new Regex(@"^(\d{8}-\d{6})(-\d+)?(-keep)?\.iff$", RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);

        // Numbered as in the game: DARK.EXE's list of ships at 4BB4C8, its places at 4CC3C2 and 4CC4E6.
        static readonly string[] Ships = { "Drakkar", "Danrik", "Duress", "Heretic", "Faldari", "Faldari Mk II", "Freij", "Freij Mk II", "Straith", "Velacia", "Skecis", "Skecis Mk II", "Kalrechi", "Aurora", "Shaman", "Karnenan", "Jendevi", "Icarus" };
        static readonly string[] Places = { "Hermes", "Crius", "Anhur", "Hades", "Hephaestus", "Bex", "Janus IV", "Karatikus", "Terrel", "Serca", "Petra", "Destinas", "Corinthias", "Desolia", "Ostinia", "Athos", "Massanas", "Leviatha",
            "Kappa Labs", "SS:Curium", "SS:Tersa", "CS:Reva", "CS:Dexros", "CS:Lironas", "CS:Pletirat", "ES:Corsas", "ES:Stanton", "ES:Sarama", "ES:Ferix", "RS:Felos", "RS:Kaldon", "RS:Craxath", "RS:Bestinium", "Kastagan", "Draknor" };

        readonly Game game;
        public string Folder => System.IO.Path.Combine(game.DataFolder, "saves");
        /// <summary>Ten entries, null for an empty slot.</summary>
        public readonly SavedGame[] Slots = new SavedGame[SlotCount];
        /// <summary>The newest first.</summary>
        public readonly List<SavedGame> Copies = new List<SavedGame>();
        public int KeptCount => Copies.Count(c => c.IsKept);

        public SaveList(Game game) { this.game = game; }

        static byte[] ReadFile(string path)
        {
            using (var file = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read))
            {
                if (file.Length < 28 || file.Length > MaxFile)
                    return null;
                var data = new byte[file.Length];
                for (int at = 0, n; at < data.Length; at += n)
                    if ((n = file.Read(data, at, data.Length - at)) <= 0)
                        return null;
                return data;
            }
        }

        static long Big(byte[] d, long at) => (long)d[at] << 24 | (long)d[at + 1] << 16 | (long)d[at + 2] << 8 | d[at + 3];
        static string Tag(byte[] d, long at) => Encoding.ASCII.GetString(d, (int)at, 4);

        /// <summary>What a saved game holds. Null if it is damaged, or one of the empty games the slots start with.</summary>
        public static SavedGame Read(byte[] data)
        {
            if (data == null || data.Length < 28 || Tag(data, 0) != "FORM" || Big(data, 4) + 8 != data.Length || Tag(data, 8) != "SAVE" || Tag(data, 12) != "NAME")
                return null;
            var save = new SavedGame { Data = data };
            for (long at = 12; at + 8 <= data.Length;)
            {
                long size = Big(data, at + 4), start = at + 8;
                if (size > data.Length - start)
                    break;
                if (at == 12)
                {
                    int end = Array.IndexOf(data, (byte)0, (int)start, (int)size);
                    save.Name = Encoding.GetEncoding(1252).GetString(data, (int)start, (end < 0 ? (int)(start + size) : end) - (int)start);
                    if (save.Name.Equals("EMPTY", StringComparison.OrdinalIgnoreCase))
                        return null;
                }
                // The player's data, 52E238 in the game: credits, place, kills and ship.
                else if (Tag(data, at) == "PLAY" && size >= 32)
                {
                    int number(int index) => BitConverter.ToInt32(data, (int)start + index * 4);
                    save.Credits = number(1);
                    save.Kills = number(4);
                    int place = number(2), ship = number(7);
                    save.Place = place >= 0 && place < Places.Length ? Places[place] : place == 35 ? "System Jump 1a" : "Unknown place " + place;
                    save.Ship = ship == -1 ? "No ship" : ship >= 0 && ship < Ships.Length ? Ships[ship] : "Unknown ship " + ship;
                    save.Rating = Rating(save.Kills);
                    return save;
                }
                at = start + size + (size & 1);
            }
            return null;
        }

        /// <summary>What the game calls a pilot with so many kills (its list at 4BD470).</summary>
        static string Rating(int kills)
        {
            int[] steps = { 0, 20, 60, 120, 240, 400, 650, 900, 1400, 2100, 3000 };
            string[] names = { "Green", "Novice", "Apprentice", "Average", "Above Average", "Reputable", "Connoisseur", "Righteous", "Specialist", "Ice Man", "Privateer" };
            return names[Math.Max(1, steps.Count(s => s <= kills)) - 1];
        }

        /// <summary>The file a slot is read from. A slot that was never saved to may still be in the game's folder.</summary>
        string SlotFile(int slot)
        {
            string name = "GAME" + slot.ToString("00") + ".IFF", own = System.IO.Path.Combine(game.DataFolder, name);
            return File.Exists(own) ? own : System.IO.Path.Combine(game.Folder, name);
        }

        /// <summary>Reads everything, and first copies the games in the slots that have no copy yet.</summary>
        public void Load()
        {
            LoadCopies();
            bool isNew = false;
            for (int slot = 0; slot < SlotCount; slot++)
            {
                string path = SlotFile(slot);
                Slots[slot] = File.Exists(path) ? Read(ReadFile(path)) : null;
                if (Slots[slot] == null)
                    continue;
                Slots[slot].Slot = slot;
                Slots[slot].Path = path;
                Slots[slot].Time = File.GetLastWriteTime(path);
                if (CopyOf(Slots[slot]) == null)
                {
                    WriteCopy(Slots[slot]);
                    LoadCopies();
                    isNew = true;
                }
            }
            if (isNew)
                DropOldest();
            foreach (SavedGame copy in Copies)
                copy.InSlots.AddRange(Slots.Where(s => s != null && s.Data.SequenceEqual(copy.Data)).Select(s => s.Slot));
        }

        public SavedGame CopyOf(SavedGame save) => Copies.FirstOrDefault(c => c.Data.Length == save.Data.Length && c.Data.SequenceEqual(save.Data));

        void LoadCopies()
        {
            Copies.Clear();
            if (!Directory.Exists(Folder))
                return;
            foreach (string path in Directory.GetFiles(Folder, "*.iff"))
            {
                Match name = CopyName.Match(System.IO.Path.GetFileName(path));
                if (!name.Success)
                    continue;
                SavedGame save = Read(ReadFile(path));
                if (save == null)
                    continue;
                save.Path = path;
                save.IsKept = name.Groups[3].Success;
                save.Time = DateTime.TryParseExact(name.Groups[1].Value, "yyyyMMdd-HHmmss", CultureInfo.InvariantCulture, DateTimeStyles.None, out DateTime time) ? time : File.GetLastWriteTime(path);
                Copies.Add(save);
            }
            Copies.Sort((a, b) => a.Time != b.Time ? b.Time.CompareTo(a.Time) : string.CompareOrdinal(b.Path, a.Path));
        }

        void WriteCopy(SavedGame save)
        {
            Directory.CreateDirectory(Folder);
            string stamp = System.IO.Path.Combine(Folder, save.Time.ToString("yyyyMMdd-HHmmss", CultureInfo.InvariantCulture)), path = stamp + ".iff";
            for (int number = 2; File.Exists(path); number++)
                path = stamp + "-" + number + ".iff";
            Write(path, save.Data, save.Time);
        }

        /// <summary>All of the file or nothing: a slot is never left half written.</summary>
        static void Write(string path, byte[] data, DateTime time)
        {
            string unfinished = path + ".tmp";
            try
            {
                using (var file = new FileStream(unfinished, FileMode.Create, FileAccess.Write, FileShare.None))
                {
                    file.Write(data, 0, data.Length);
                    file.Flush(true);
                }
                File.SetLastWriteTime(unfinished, time);
                if (File.Exists(path))
                    File.Replace(unfinished, path, null);
                else
                    File.Move(unfinished, path);
            }
            finally
            {
                if (File.Exists(unfinished))
                    File.Delete(unfinished);
            }
        }

        void DropOldest()
        {
            foreach (SavedGame old in Copies.Where(c => !c.IsKept).Reverse().Take(Copies.Count - MaxCopies).ToList())
            {
                File.Delete(old.Path);
                Copies.Remove(old);
            }
        }

        /// <summary>Puts a copy into a slot. The game that was there is among the copies before it is replaced.</summary>
        public void PutInSlot(SavedGame copy, int slot)
        {
            if (game.IsRunning())
                throw new IOException("Close the game first. It would not notice the change, and could save over it.");
            // Read again: the game may have saved since the page was drawn.
            string path = copy.Path;
            Load();
            SavedGame now = Copies.FirstOrDefault(c => c.Path == path);
            if (now == null)
                throw new IOException("This copy is gone. Newer ones have taken its place.");
            string old = SlotFile(slot);
            if (Slots[slot] == null && File.Exists(old) && !IsEmptyGame(ReadFile(old)))
                throw new IOException("Slot " + (slot + 1) + " holds a file that cannot be read as a saved game, so it is left alone.");
            if (Slots[slot] != null && CopyOf(Slots[slot]) == null)
                throw new IOException("The game in slot " + (slot + 1) + " could not be copied, so it is left alone.");
            Write(System.IO.Path.Combine(game.DataFolder, "GAME" + slot.ToString("00") + ".IFF"), now.Data, now.Time);
            Load();
        }

        static bool IsEmptyGame(byte[] data) =>
            data != null && Tag(data, 0) == "FORM" && Tag(data, 8) == "SAVE" && Tag(data, 12) == "NAME" && Encoding.ASCII.GetString(data, 20, 6).Equals("EMPTY\0", StringComparison.OrdinalIgnoreCase);

        /// <summary>A copy that is kept does not make room for newer ones.</summary>
        public void Keep(SavedGame copy, bool isKept)
        {
            if (isKept == copy.IsKept)
                return;
            if (isKept && KeptCount >= MaxKept)
                throw new IOException("At most " + MaxKept + " can always be kept, so that there is room for new ones.");
            string stem = copy.Path.Substring(0, copy.Path.Length - (copy.IsKept ? 9 : 4)), path = stem + (isKept ? "-keep.iff" : ".iff");
            for (int number = 2; File.Exists(path); number++)
                path = Regex.Replace(stem, @"(\d{8}-\d{6})-\d+$", "$1") + "-" + number + (isKept ? "-keep.iff" : ".iff");
            File.Move(copy.Path, path);
            copy.Path = path;
            copy.IsKept = isKept;
        }

        public void Delete(SavedGame copy)
        {
            File.Delete(copy.Path);
            Copies.Remove(copy);
        }
    }
}
