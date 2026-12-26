using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
using Microsoft.Win32.SafeHandles;

namespace P2Launcher
{
    /// <summary>One saved game, in a slot of the game or among the copies.</summary>
    public class SavedGame
    {
        /// <summary>0 to 9 for the game's own places, -1 for a copy.</summary>
        public int Slot = -1;
        public string Path = "", Name = "", Place = "", Ship = "", Rating = "";
        /// <summary>When the game itself was saved.</summary>
        public DateTime Time;
        /// <summary>When the copy was put aside, UTC. This decides which one goes first.</summary>
        public DateTime Stamp;
        public int Credits, Kills;
        public bool IsKept;
        /// <summary>Made by the patch or the launcher, which its name and content prove. No other file is ever renamed or cleaned up.</summary>
        public bool IsManaged;
        /// <summary>Why it cannot be put into a slot. Empty if it is complete.</summary>
        public string Fault = "";
        /// <summary>The slots which hold the same game, for a copy.</summary>
        public List<int> InSlots = new List<int>();
        public byte[] Data;
    }

    /// <summary>
    /// The game's ten slots and the copies of them. The patch makes the copies while playing. The names, and which copy goes when
    /// there are too many, are explained in Mod_Saves.cpp and have to be the same there.
    /// </summary>
    public class SaveList
    {
        public const int MaxCopies = 50, MaxKept = 40, SlotCount = 10;
        const int MaxFile = 4 << 20;
        const string StampFormat = "yyyyMMdd-HHmmss";
        static readonly Regex CopyName = new Regex(@"\A([0-9]{8}-[0-9]{6})-([0-9a-f]{16})(-keep)?\.iff\z", RegexOptions.CultureInvariant);
        // Shown as well, but never cleaned up: copies of builds 52 and 53, and those of a recovery start.
        // What was in a slot and was no complete game when it was saved over. While there is one, nothing is cleaned up.
        static readonly Regex DamagedName = new Regex(@"\A[0-9]{8}-[0-9]{6}-[0-9a-f]{16}-damaged\.iff\z", RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);
        static readonly Regex OtherName = new Regex(@"\A[0-9]{8}-[0-9]{6}(-[0-9]+)?(-keep)?\.iff\z|\A[0-9]{8}-[0-9]{6}-[0-9a-f]{16}-recovery\.iff\z", RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);

        // The empty game in the slots of a new installation, to the byte.
        static readonly byte[] EmptyGame = Encoding.ASCII.GetBytes("FORM\0\0\0\u0012SAVENAME\0\0\0\u0006EMPTY\0");

        // What the game writes after the name, in this order (its list at 4CD8E0). It reads each block into a place of just this size.
        static readonly (string Tag, int Size)[] Blocks = {
            ("VARS", 196), ("BITS", 68), ("PLAY", 200), ("MOUN", 192), ("PUSH", 78240), ("MISN", 2740), ("MAIL", 100), ("PSHI", 80), ("PEQU", 384), ("PCOM", 420), ("NEWS", 1040), ("BBS_", 828),
            ("ALIV", 224), ("LAND", 4), ("MILE", 4), ("CURR", 4), ("NPLA", 4), ("NREP", 4), ("NDUR", 4), ("GNEW", 4), ("NUMS", 4), ("CLOK", 8), ("TIME", 12) };
        const int LongestName = 30;

        // Numbered as in the game: DARK.EXE's list of ships at 4BB4C8, its places at 4CC3C2 and 4CC4E6.
        static readonly string[] Ships = { "Drakkar", "Danrik", "Duress", "Heretic", "Faldari", "Faldari Mk II", "Freij", "Freij Mk II", "Straith", "Velacia", "Skecis", "Skecis Mk II", "Kalrechi", "Aurora", "Shaman", "Karnenan", "Jendevi", "Icarus" };
        static readonly string[] Places = { "Hermes", "Crius", "Anhur", "Hades", "Hephaestus", "Bex", "Janus IV", "Karatikus", "Terrel", "Serca", "Petra", "Destinas", "Corinthias", "Desolia", "Ostinia", "Athos", "Massanas", "Leviatha",
            "Kappa Labs", "SS:Curium", "SS:Tersa", "CS:Reva", "CS:Dexros", "CS:Lironas", "CS:Pletirat", "ES:Corsas", "ES:Stanton", "ES:Sarama", "ES:Ferix", "RS:Felos", "RS:Kaldon", "RS:Craxath", "RS:Bestinium", "Kastagan", "Draknor" };

        readonly Game game;
        public string Folder => System.IO.Path.Combine(game.DataFolder, "saves");
        /// <summary>Ten entries, null for a slot without a game that can be shown.</summary>
        public readonly SavedGame[] Slots = new SavedGame[SlotCount];
        /// <summary>Why it is not certain what is in a slot. Empty if it has no file, the empty game or a complete one.</summary>
        public readonly string[] SlotFaults = new string[SlotCount];
        /// <summary>The newest first. Those which are not managed are in it too.</summary>
        public readonly List<SavedGame> Copies = new List<SavedGame>();
        IEnumerable<SavedGame> Managed => Copies.Where(c => c.IsManaged);
        public int ManagedCount => Managed.Count();
        public int KeptCount => Managed.Count(c => c.IsKept);
        /// <summary>Why nothing is cleaned up now. Empty if everything is certain.</summary>
        public string Unsure { get; private set; } = "";

        public SaveList(Game game) { this.game = game; }

        /// <summary>Null only if there is no such file. Throws if there is one that cannot be read.</summary>
        static byte[] ReadFile(string path)
        {
            try
            {
                using (var file = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read))
                    return ReadAll(file);
            }
            catch (FileNotFoundException) { return null; }
            catch (DirectoryNotFoundException) { return null; }
        }

        static byte[] ReadAll(FileStream file)
        {
            if (file.Length > MaxFile)
                throw new IOException("This file is too large for a saved game.");
            var data = new byte[file.Length];
            for (int at = 0, n; at < data.Length; at += n)
                if ((n = file.Read(data, at, data.Length - at)) <= 0)
                    throw new IOException("This file cannot be read to its end.");
            return data;
        }

        static long Big(byte[] d, long at) => (long)d[at] << 24 | (long)d[at + 1] << 16 | (long)d[at + 2] << 8 | d[at + 3];
        static string Tag(byte[] d, long at) => Encoding.ASCII.GetString(d, (int)at, 4);

        /// <summary>Why the game could not load all of this. Empty if every block is there, in its place and of the right size.</summary>
        public static string FindFault(byte[] data)
        {
            if (data == null || data.Length < 28 || Tag(data, 0) != "FORM" || Big(data, 4) + 8 != data.Length || Tag(data, 8) != "SAVE" || Tag(data, 12) != "NAME")
                return "it is no saved game, or it is cut off";
            long size = Big(data, 16), at = 20 + size + (size & 1);
            if (size < 1 || size > LongestName || at > data.Length || Array.IndexOf(data, (byte)0, 20, (int)size) < 0)
                return "its name is damaged";
            foreach (var block in Blocks)
            {
                if (at + 8 > data.Length || Tag(data, at) != block.Tag)
                    return "the part " + block.Tag.TrimEnd('_') + " is missing";
                if (Big(data, at + 4) != block.Size || at + 8 + block.Size > data.Length)
                    return "the part " + block.Tag.TrimEnd('_') + " is damaged";
                at += 8 + block.Size;
            }
            return at == data.Length ? "" : "there is something unknown at its end";
        }

        /// <summary>
        /// What can be shown of a saved game. Null if it is no whole file, or the empty game the slots start with: the same test as Is_Save in Mod_Saves.cpp. That it can be shown does not mean that it can be put into a slot, see Fault.
        /// </summary>
        public static SavedGame Read(byte[] data)
        {
            if (data == null || data.Length < 28 || Tag(data, 0) != "FORM" || Big(data, 4) + 8 != data.Length || Tag(data, 8) != "SAVE" || Tag(data, 12) != "NAME")
                return null;
            var save = new SavedGame { Data = data, Fault = FindFault(data), Name = "?", Place = "Unknown", Ship = "Unknown", Rating = "Unknown" };
            for (long at = 12; at + 8 <= data.Length;)
            {
                long size = Big(data, at + 4), start = at + 8;
                if (size > data.Length - start)
                    break;
                if (at == 12)
                {
                    int end = Array.IndexOf(data, (byte)0, (int)start, (int)size);
                    save.Name = Encoding.GetEncoding(1252).GetString(data, (int)start, (end < 0 ? (int)(start + size) : end) - (int)start);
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
            return save;
        }

        /// <summary>What the game calls a pilot with so many kills (its list at 4BD470).</summary>
        static string Rating(int kills)
        {
            int[] steps = { 0, 20, 60, 120, 240, 400, 650, 900, 1400, 2100, 3000 };
            string[] names = { "Green", "Novice", "Apprentice", "Average", "Above Average", "Reputable", "Connoisseur", "Righteous", "Specialist", "Ice Man", "Privateer" };
            return names[Math.Max(1, steps.Count(s => s <= kills)) - 1];
        }

        string OwnFile(int slot) => System.IO.Path.Combine(game.DataFolder, "GAME" + slot.ToString("00") + ".IFF");

        /// <summary>
        /// The file a slot is read from, and what is in it: null if there is none. A slot that was never saved to may still be in the
        /// game's folder. Only then: if the player's own file is there and cannot be read, the other one says nothing about it.
        /// </summary>
        byte[] ReadSlot(int slot, out string path)
        {
            path = OwnFile(slot);
            byte[] data = ReadFile(path);
            if (data != null || string.Equals(game.DataFolder, game.Folder, StringComparison.OrdinalIgnoreCase))
                return data;
            path = System.IO.Path.Combine(game.Folder, "GAME" + slot.ToString("00") + ".IFF");
            return ReadFile(path);
        }

        /// <summary>Reads everything, and first copies the games in the slots that have no copy yet.</summary>
        public void Load()
        {
            LoadCopies();
            for (int slot = 0; slot < SlotCount; slot++)
            {
                Slots[slot] = null;
                SlotFaults[slot] = "";
                byte[] data;
                string path;
                try
                {
                    data = ReadSlot(slot, out path);
                }
                catch (Exception error) when (error is IOException || error is UnauthorizedAccessException)
                {
                    SlotFaults[slot] = error.Message;
                    continue;
                }
                if (data == null || data.SequenceEqual(EmptyGame))
                    continue;
                SlotFaults[slot] = FindFault(data);
                Slots[slot] = Read(data);
                if (Slots[slot] == null)
                    continue;
                Slots[slot].Slot = slot;
                Slots[slot].Path = path;
                Slots[slot].Time = File.GetLastWriteTime(path);
                if (CopyOf(Slots[slot]) == null)
                    WriteCopy(Slots[slot]);
            }
            string faults = string.Join(" and ", Enumerable.Range(0, SlotCount).Where(i => SlotFaults[i] != "").Select(i => (i + 1).ToString()));
            if (faults != "")
                Unsure = "slot " + faults + " cannot be read as a complete saved game";
            DropOldest();
            foreach (SavedGame copy in Copies)
                copy.InSlots.AddRange(Slots.Where(s => s != null && s.Data.SequenceEqual(copy.Data)).Select(s => s.Slot));
        }

        /// <summary>The managed copy of a game. Only that one counts as a copy.</summary>
        public SavedGame CopyOf(SavedGame save) => Managed.FirstOrDefault(c => c.Data.Length == save.Data.Length && c.Data.SequenceEqual(save.Data));

        static string Mark(byte[] data)
        {
            using (SHA256 hash = SHA256.Create())
                return BitConverter.ToString(hash.ComputeHash(data), 0, 8).Replace("-", "").ToLowerInvariant();
        }

        /// <summary>True if the file is a copy that the patch or the launcher made: its name is exactly like theirs and says what is in it.</summary>
        public static bool IsManagedCopy(string name, byte[] data, out DateTime stamp)
        {
            Match match = CopyName.Match(name);
            stamp = default(DateTime);
            return match.Success && DateTime.TryParseExact(match.Groups[1].Value, StampFormat, CultureInfo.InvariantCulture, DateTimeStyles.AssumeUniversal | DateTimeStyles.AdjustToUniversal, out stamp) &&
                stamp.Year >= 1980 && match.Groups[2].Value == Mark(data);
        }

        static string CopyFile(DateTime stamp, byte[] data, bool isKept) => stamp.ToString(StampFormat, CultureInfo.InvariantCulture) + "-" + Mark(data) + (isKept ? "-keep.iff" : ".iff");

        /// <summary>Later than every copy there is, also when the clock was put back.</summary>
        DateTime NextStamp()
        {
            DateTime now = DateTime.UtcNow;
            now = now.AddTicks(-(now.Ticks % TimeSpan.TicksPerSecond));
            foreach (SavedGame copy in Managed)
                if (copy.Stamp.AddSeconds(1) > now)
                    now = copy.Stamp.AddSeconds(1);
            return now;
        }

        void LoadCopies()
        {
            Copies.Clear();
            Unsure = "";
            if (!Directory.Exists(Folder))
                return;
            foreach (string path in Directory.GetFiles(Folder, "*.iff"))
            {
                string name = System.IO.Path.GetFileName(path);
                bool isDamaged = DamagedName.IsMatch(name);
                if (isDamaged)
                    Unsure = "what was in a damaged slot is still among the copies";
                else if (!CopyName.IsMatch(name) && !OtherName.IsMatch(name))
                    continue;
                SavedGame save = null;
                try
                {
                    byte[] data = ReadFile(path);
                    save = Read(data);
                    if (save == null && isDamaged && data != null)
                        save = new SavedGame { Data = data, Fault = FindFault(data), Name = "Damaged file", Place = "Unknown", Ship = "Unknown", Rating = "Unknown" };
                    if (save == null)
                        continue;
                    save.Time = File.GetLastWriteTime(path);
                }
                catch (Exception error) when (error is IOException || error is UnauthorizedAccessException)
                {
                    Unsure = "a copy cannot be read now";
                    continue;
                }
                save.Path = path;
                save.IsManaged = IsManagedCopy(name, save.Data, out save.Stamp);
                save.IsKept = save.IsManaged && name.EndsWith("-keep.iff", StringComparison.Ordinal);
                Copies.Add(save);
            }
            Sort();
        }

        void Sort() => Copies.Sort((a, b) => a.Time != b.Time ? b.Time.CompareTo(a.Time) : a.Stamp != b.Stamp ? b.Stamp.CompareTo(a.Stamp) : string.CompareOrdinal(b.Path, a.Path));

        void WriteCopy(SavedGame save)
        {
            Directory.CreateDirectory(Folder);
            DateTime stamp = NextStamp();
            string path = System.IO.Path.Combine(Folder, CopyFile(stamp, save.Data, false));
            Write(path, save.Data, save.Time, false);
            SavedGame copy = Read(save.Data);
            copy.Path = path;
            copy.Time = save.Time;
            copy.Stamp = stamp;
            copy.IsManaged = true;
            Copies.Add(copy);
            Sort();
        }

        /// <summary>All of the file or nothing: a slot is never left half written, and only a slot is ever written over.</summary>
        static void Write(string path, byte[] data, DateTime time, bool mayReplace)
        {
            // CreateNew: the file is ours, so it can be deleted again. Nobody else's is.
            string unfinished = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
            var file = new FileStream(unfinished, FileMode.CreateNew, FileAccess.Write, FileShare.None);
            try
            {
                using (file)
                {
                    file.Write(data, 0, data.Length);
                    file.Flush(true);
                }
                File.SetLastWriteTime(unfinished, time);
                if (!data.SequenceEqual(File.ReadAllBytes(unfinished)))
                    throw new IOException("What was written to the disk is not what should be there.");
                if (mayReplace && File.Exists(path))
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

        /// <summary>Deletes a file only if it still holds what was read from it.</summary>
        static bool DeleteSame(string path, byte[] expected)
        {
            using (var file = SameFile.Hold(path, expected))
                return file != null && file.Delete();
        }

        /// <summary>
        /// Above the limit the copy put aside longest ago goes. Marked ones stay, games in a slot stay, and so does the latest of
        /// the others, which is the game that was last replaced in a slot. Nothing goes while it is not certain what is in every slot:
        /// the oldest copy may be the only good one of a damaged game.
        /// </summary>
        void DropOldest()
        {
            int left = ManagedCount;
            if (Unsure != "" || left <= MaxCopies)
                return;
            List<SavedGame> free = Managed.Where(c => !c.IsKept && !Slots.Any(s => s != null && s.Data.SequenceEqual(c.Data))).OrderBy(c => c.Stamp).ThenBy(c => c.Path, StringComparer.Ordinal).ToList();
            for (int i = 0; i + 1 < free.Count && left > MaxCopies; i++)
                try
                {
                    if (!DeleteSame(free[i].Path, free[i].Data))
                        continue;
                    Copies.Remove(free[i]);
                    left--;
                }
                catch (Exception error) when (error is IOException || error is UnauthorizedAccessException) { }
        }

        /// <summary>Puts a copy into a slot. The game that was there is among the copies before it is replaced, and stays there.</summary>
        public void PutInSlot(SavedGame copy, int slot)
        {
            if (game.IsRunning())
                throw new IOException("Close the game first. It would not notice the change, and could save over it.");
            // Read again: the game may have saved since the page was drawn.
            string path = copy.Path;
            Load();
            SavedGame now = Copies.FirstOrDefault(c => c.Path == path);
            if (now == null || !now.Data.SequenceEqual(copy.Data))
                throw new IOException("This copy is gone or was changed. Choose it again.");
            if (now.Fault != "")
                throw new IOException("This saved game is not complete: " + now.Fault + ". The game could not load it, so the slot is left alone.");
            if (Slots[slot] == null && SlotFaults[slot] != "")
                throw new IOException("Slot " + (slot + 1) + " holds a file that is not a whole saved game, so it is left alone. Choose another slot.");
            // Nobody can write to the old file from here on until the new one is in its place.
            string own = OwnFile(slot);
            using (FileStream old = File.Exists(own) ? new FileStream(own, FileMode.Open, FileAccess.Read, FileShare.Read | FileShare.Delete) : null)
            {
                if (old != null && !ReadAll(old).SequenceEqual(Slots[slot]?.Data ?? EmptyGame))
                    throw new IOException("Slot " + (slot + 1) + " was changed just now, so it is left alone. Choose it again.");
                if (Slots[slot] != null)
                {
                    if (Slots[slot].Data.SequenceEqual(now.Data))
                        return;
                    SavedGame before = CopyOf(Slots[slot]);
                    if (before == null || !File.ReadAllBytes(before.Path).SequenceEqual(Slots[slot].Data))
                        throw new IOException("The game in slot " + (slot + 1) + " could not be copied, so it is left alone.");
                    if (SlotFaults[slot] != "")
                        KeepDamaged(Slots[slot]);
                    // It leaves its slot now, so of the games in no slot it is the latest.
                    if (!before.IsKept && Managed.Any(c => c.Stamp > before.Stamp))
                        Rename(before, NextStamp(), false);
                }
                Write(own, now.Data, now.Time, old != null);
            }
            Load();
        }

        /// <summary>A second copy of a damaged game that leaves its slot. Its good copy may be the oldest, so nothing goes while this one is there.</summary>
        void KeepDamaged(SavedGame save)
        {
            string mark = Mark(save.Data);
            if (Copies.Any(c => DamagedName.IsMatch(System.IO.Path.GetFileName(c.Path)) && c.Data.SequenceEqual(save.Data)))
                return;
            Write(System.IO.Path.Combine(Folder, NextStamp().ToString(StampFormat, CultureInfo.InvariantCulture) + "-" + mark + "-damaged.iff"), save.Data, save.Time, false);
        }

        /// <summary>Only the very file that was read: another one in its place keeps its name.</summary>
        void Rename(SavedGame copy, DateTime stamp, bool isKept)
        {
            string path = System.IO.Path.Combine(Folder, CopyFile(stamp, copy.Data, isKept));
            using (var file = SameFile.Hold(copy.Path, copy.Data))
            {
                if (file == null)
                    throw new IOException("This file has changed since the list was made, so it is left alone.");
                file.Rename(path);
            }
            copy.Path = path;
            copy.Stamp = stamp;
            copy.IsKept = isKept;
        }

        /// <summary>A copy that is kept does not make room for newer ones.</summary>
        public void Keep(SavedGame copy, bool isKept)
        {
            if (isKept == copy.IsKept)
                return;
            if (isKept && KeptCount >= MaxKept)
                throw new IOException("At most " + MaxKept + " can always be kept, so that there is room for new ones.");
            if (!copy.IsManaged)
                throw new IOException("This file is not one of the copies made here. It stays anyway.");
            Rename(copy, copy.Stamp, isKept);
        }

        public void Delete(SavedGame copy)
        {
            if (!DeleteSame(copy.Path, copy.Data))
                throw new IOException("This file has changed since it was read, so it is left alone.");
            Copies.Remove(copy);
        }
    }

    /// <summary>
    /// A file that is known to hold what was read from it before. Nobody can write to it, rename or delete it until this is
    /// disposed, and what is done here is done to this file, not to whatever has its name.
    /// </summary>
    sealed class SameFile : IDisposable
    {
        [DllImport("kernel32", CharSet = CharSet.Unicode, SetLastError = true)]
        static extern SafeFileHandle CreateFileW(string name, uint access, uint share, IntPtr security, uint how, uint flags, IntPtr template);
        [DllImport("kernel32", SetLastError = true)]
        static extern bool SetFileInformationByHandle(SafeFileHandle file, int kind, byte[] info, int size);
        const uint GenericRead = 0x80000000, DeleteAccess = 0x10000, ShareRead = 1, OpenExisting = 3;
        const int RenameInfo = 3, DispositionInfo = 4;

        readonly FileStream file;
        readonly string path;
        SameFile(FileStream file, string path) { this.file = file; this.path = path; }

        /// <summary>Null if the file is gone or holds something else.</summary>
        public static SameFile Hold(string path, byte[] expected)
        {
            SafeFileHandle handle = CreateFileW(path, GenericRead | DeleteAccess, ShareRead, IntPtr.Zero, OpenExisting, 0, IntPtr.Zero);
            if (handle.IsInvalid)
            {
                int error = Marshal.GetLastWin32Error();
                if (error == 2 || error == 3)
                    return null;
                throw Problem(error, path);
            }
            var file = new FileStream(handle, FileAccess.Read);
            var data = new byte[expected.Length];
            int at = 0;
            for (int n; at < data.Length && (n = file.Read(data, at, data.Length - at)) > 0;)
                at += n;
            if (file.Length == expected.Length && at == data.Length && data.SequenceEqual(expected))
                return new SameFile(file, path);
            file.Dispose();
            return null;
        }

        static IOException Problem(int error, string path) => new IOException(System.IO.Path.GetFileName(path) + ": " + new System.ComponentModel.Win32Exception(error).Message);

        public bool Delete()
        {
            if (!SetFileInformationByHandle(file.SafeFileHandle, DispositionInfo, new byte[] { 1 }, 1))
                throw Problem(Marshal.GetLastWin32Error(), path);
            return true;
        }

        /// <summary>Never over another file.</summary>
        public void Rename(string to)
        {
            // FILE_RENAME_INFO: whether to replace, a folder, the length of the name in bytes, the name.
            byte[] name = Encoding.Unicode.GetBytes(to), info = new byte[2 * IntPtr.Size + 4 + name.Length + 2];
            BitConverter.GetBytes(name.Length).CopyTo(info, 2 * IntPtr.Size);
            name.CopyTo(info, 2 * IntPtr.Size + 4);
            if (!SetFileInformationByHandle(file.SafeFileHandle, RenameInfo, info, info.Length))
                throw Problem(Marshal.GetLastWin32Error(), path);
        }

        public void Dispose() => file.Dispose();
    }
}
