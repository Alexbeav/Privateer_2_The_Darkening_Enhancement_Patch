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
    /// <summary>
    /// What is in a slot. Empty is the file for an empty slot that comes with the game. Missing is no file at all, which every
    /// installation has: then nobody knows what was in it. Unreadable is a file that Windows does not let us read.
    /// </summary>
    public enum SlotState { Game, Empty, Missing, Damaged, Unreadable }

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
        /// <summary>A note in place of what was in a damaged slot. It keeps the copies from being cleaned up until it is deleted.</summary>
        public bool IsNote;
        /// <summary>What is in the file: SHA-256 and length. The content itself is not kept in memory, as there can be very many copies.</summary>
        public string Id = "";
        /// <summary>The content, read again. Throws if the file does not hold what it held when it was read first.</summary>
        public byte[] Data => SaveList.ReadSame(Path, Id);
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
        // What was in a slot and was no complete game when it was saved over. While there is one, nothing is cleaned up.
        static readonly Regex DamagedName = new Regex(@"\A[0-9]{8}-[0-9]{6}-[0-9a-f]{16}-damaged\.iff\z", RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);
        // Shown as well, but never cleaned up: copies of builds 52 and 53, those of a recovery start, and what stepped aside in Exchange.
        static readonly Regex OtherName = new Regex(@"\A[0-9]{8}-[0-9]{6}(-[0-9]+)?(-keep)?\.iff\z|\A[0-9]{8}-[0-9]{6}-[0-9a-f]{16}(-recovery|-[0-9a-f]{8}-displaced)\.iff\z", RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);

        // Mod_Saves.cpp writes it when it cannot keep what is in a slot, as a "-damaged" file or, if that fails, beside the slots.
        const string NoteStart = "Privateer 2 backup protection";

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
        /// <summary>Why it is not certain what is in a slot. Empty if it has the empty game or a complete one.</summary>
        public readonly string[] SlotFaults = new string[SlotCount];
        public readonly SlotState[] SlotStates = new SlotState[SlotCount];
        /// <summary>For a file in a slot that is no saved game: what is in it, and where it is. It is only replaced by someone who saw just this.</summary>
        public readonly string[] SlotIds = new string[SlotCount];
        readonly string[] slotPaths = new string[SlotCount];
        /// <summary>The newest first. Those which are not managed are in it too.</summary>
        public readonly List<SavedGame> Copies = new List<SavedGame>();
        IEnumerable<SavedGame> Managed => Copies.Where(c => c.IsManaged);
        public int ManagedCount => Managed.Count();
        public int KeptCount => Managed.Count(c => c.IsKept);
        /// <summary>Why nothing is cleaned up now. Empty if everything is certain.</summary>
        public string Unsure { get; private set; } = "";
        /// <summary>When the list was made. Then nothing was cleaned up either.</summary>
        public bool IsGameRunning { get; private set; }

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

        public static string IdOf(byte[] data)
        {
            using (SHA256 hash = SHA256.Create())
                return BitConverter.ToString(hash.ComputeHash(data)).Replace("-", "").ToLowerInvariant() + ":" + data.Length;
        }

        public static byte[] ReadSame(string path, string id)
        {
            byte[] data = ReadFile(path);
            if (data == null || IdOf(data) != id)
                throw new IOException("This file is gone or was changed since the list was made.");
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
            var save = new SavedGame { Id = IdOf(data), Fault = FindFault(data), Name = "?", Place = "Unknown", Ship = "Unknown", Rating = "Unknown" };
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

        /// <summary>
        /// Where a user's files are kept apart, a slot whose own file is lost looks like one that was never saved to: the game's folder
        /// still has the file it came with. So for each slot with a file of its own there is a mark among the copies. The patch makes
        /// the same one, see Mod_Saves.cpp. Throws if the mark cannot be written: then it is not certain either.
        /// </summary>
        bool IsCertain(int slot, string path)
        {
            if (string.Equals(game.DataFolder, game.Folder, StringComparison.OrdinalIgnoreCase))
                return true;
            string mark = System.IO.Path.Combine(Folder, "slot-" + (slot + 1) + "-has-its-own-file.txt");
            bool isOwn = path == OwnFile(slot);
            // Not File.Exists: that also says no if it is not allowed to look.
            try
            {
                File.GetAttributes(mark);
                return isOwn;
            }
            catch (FileNotFoundException) { }
            catch (DirectoryNotFoundException) { }
            if (isOwn)
            {
                Directory.CreateDirectory(Folder);
                Write(mark, Encoding.ASCII.GetBytes("Privateer 2: slot " + (slot + 1) + " has a file of its own in the folder above this one.\r\nIf that file is missing, no backup is cleaned up while this one is here. Delete this one if the slot needs no file of its own any more.\r\n"), DateTime.Now);
            }
            return true;
        }

        /// <summary>Reads everything, and first copies the games in the slots that have no copy yet.</summary>
        public void Load() => Load(true);

        void Load(bool isCleaning)
        {
            IsGameRunning = game.IsRunning();
            LoadCopies();
            for (int slot = 0; slot < SlotCount; slot++)
            {
                Slots[slot] = null;
                SlotFaults[slot] = SlotIds[slot] = slotPaths[slot] = "";
                SlotStates[slot] = SlotState.Unreadable;
                byte[] data;
                string path;
                bool isLost;
                try
                {
                    data = ReadSlot(slot, out path);
                    isLost = data == null || !IsCertain(slot, path);
                }
                catch (Exception error) when (error is IOException || error is UnauthorizedAccessException)
                {
                    SlotFaults[slot] = error.Message;
                    continue;
                }
                SlotStates[slot] = isLost ? SlotState.Missing : SlotState.Empty;
                if (isLost)
                    SlotFaults[slot] = "its file " + System.IO.Path.GetFileName(path) + " is missing" + (data == null ? "" : " from your own folder");
                if (data == null || data.SequenceEqual(EmptyGame))
                    continue;
                string fault = FindFault(data);
                if (!isLost)
                {
                    SlotStates[slot] = fault == "" ? SlotState.Game : SlotState.Damaged;
                    SlotFaults[slot] = fault;
                }
                Slots[slot] = Read(data);
                if (Slots[slot] == null)
                {
                    SlotIds[slot] = IdOf(data);
                    slotPaths[slot] = path;
                    continue;
                }
                Slots[slot].Slot = slot;
                Slots[slot].Path = path;
                Slots[slot].Time = File.GetLastWriteTime(path);
                if (CopyOf(Slots[slot]) == null)
                    WriteCopy(Slots[slot], data);
            }
            string numbers(Func<int, bool> which) => string.Join(" and ", Enumerable.Range(0, SlotCount).Where(which).Select(i => (i + 1).ToString()));
            string gone = numbers(i => SlotStates[i] == SlotState.Missing), faults = numbers(i => SlotFaults[i] != "" && SlotStates[i] != SlotState.Missing);
            if (gone + faults != "")
                Unsure = (gone == "" ? "" : "the file of slot " + gone + " is missing") + (gone == "" || faults == "" ? "" : ", and ") + (faults == "" ? "" : "slot " + faults + " cannot be read as a complete saved game");
            // Only the running game knows of a slot it saved over when it could not write a note. So until it is closed nothing goes.
            if (!(IsGameRunning |= game.IsRunning()) && isCleaning)
                DropOldest();
            foreach (SavedGame copy in Copies)
                copy.InSlots.AddRange(Slots.Where(s => s != null && s.Id == copy.Id).Select(s => s.Slot));
        }

        /// <summary>The managed copy of a game. Only that one counts as a copy.</summary>
        public SavedGame CopyOf(SavedGame save) => Managed.FirstOrDefault(c => c.Id == save.Id);

        static string Mark(string id) => id.Substring(0, 16);

        /// <summary>True if the file is a copy that the patch or the launcher made: its name is exactly like theirs and says what is in it.</summary>
        public static bool IsManagedCopy(string name, byte[] data, out DateTime stamp)
        {
            Match match = CopyName.Match(name);
            stamp = default(DateTime);
            return match.Success && DateTime.TryParseExact(match.Groups[1].Value, StampFormat, CultureInfo.InvariantCulture, DateTimeStyles.AssumeUniversal | DateTimeStyles.AdjustToUniversal, out stamp) &&
                stamp.Year >= 1980 && match.Groups[2].Value == Mark(IdOf(data));
        }

        static string CopyFile(DateTime stamp, string id, bool isKept) => stamp.ToString(StampFormat, CultureInfo.InvariantCulture) + "-" + Mark(id) + (isKept ? "-keep.iff" : ".iff");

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
            MoveNotes();
            if (!Directory.Exists(Folder))
                return;
            foreach (string path in Directory.GetFiles(Folder, "*.iff"))
            {
                string name = System.IO.Path.GetFileName(path);
                bool isDamaged = DamagedName.IsMatch(name);
                if (isDamaged && Unsure == "")
                    Unsure = "what was in a damaged slot is still among the copies";
                if (!isDamaged && !CopyName.IsMatch(name) && !OtherName.IsMatch(name))
                    continue;
                SavedGame save = null;
                try
                {
                    byte[] data = ReadFile(path);
                    save = Read(data);
                    if (save == null && isDamaged && data != null)
                        save = new SavedGame { Id = IdOf(data), IsNote = IsNote(data), Fault = FindFault(data), Name = IsNote(data) ? "Backup protection" : "Damaged file", Place = "Unknown", Ship = "Unknown", Rating = "Unknown" };
                    if (save == null)
                        continue;
                    save.Time = File.GetLastWriteTime(path);
                    save.Path = path;
                    save.IsManaged = IsManagedCopy(name, data, out save.Stamp);
                }
                catch (Exception error) when (error is IOException || error is UnauthorizedAccessException)
                {
                    Unsure = "a copy cannot be read now";
                    continue;
                }
                save.IsKept = save.IsManaged && name.EndsWith("-keep.iff", StringComparison.Ordinal);
                Copies.Add(save);
            }
            Sort();
        }

        void Sort() => Copies.Sort((a, b) => a.Time != b.Time ? b.Time.CompareTo(a.Time) : a.Stamp != b.Stamp ? b.Stamp.CompareTo(a.Stamp) : string.CompareOrdinal(b.Path, a.Path));

        /// <summary>The whole text of a note. The patch has the same, see Mod_Saves.cpp.</summary>
        static byte[] NoteOf(int slot) => Encoding.ASCII.GetBytes(NoteStart + "\r\nSlot " + slot + " was saved over while it could not be read or copied.\r\nThe oldest backup may be its only good one, so no backup is cleaned up while this file is here.\r\n");

        static bool IsNote(byte[] data) => Encoding.ASCII.GetString(data, 0, Math.Min(data.Length, NoteStart.Length)) == NoteStart;

        /// <summary>
        /// A note that the patch had to write beside the slots goes to the copies, where it is shown and can be deleted. Not while the
        /// game runs, which does that itself. Only the note of that slot, to the byte: another file with its name is the player's. What
        /// begins like a note but is none stays where it is, and nothing is cleaned up.
        /// </summary>
        void MoveNotes()
        {
            for (int slot = 1; slot <= SlotCount; slot++)
            {
                string path = System.IO.Path.Combine(game.DataFolder, "p2_dark_en_protect_" + slot + ".txt");
                try
                {
                    byte[] data = ReadFile(path);
                    if (data == null)
                        continue;
                    bool isNote = data.SequenceEqual(NoteOf(slot));
                    if (!isNote && !data.Take(NoteStart.Length).SequenceEqual(NoteOf(slot).Take(Math.Min(data.Length, NoteStart.Length))))
                        continue;
                    if (!isNote || game.IsRunning())
                    {
                        Unsure = "there is a note about slot " + slot + " (" + System.IO.Path.GetFileName(path) + ")" + (isNote ? "" : ", which is not whole");
                        continue;
                    }
                    Directory.CreateDirectory(Folder);
                    KeepDamaged(data, File.GetLastWriteTime(path));
                    using (SameFile file = SameFile.Hold(path, IdOf(data)))
                        file?.Delete();
                }
                catch (Exception error) when (error is IOException || error is UnauthorizedAccessException)
                {
                    Unsure = "slot " + slot + " was saved over while it could not be read, and the note about it (" + System.IO.Path.GetFileName(path) + ") cannot be moved to the copies";
                }
            }
        }

        void WriteCopy(SavedGame save, byte[] data)
        {
            Directory.CreateDirectory(Folder);
            DateTime stamp = NextStamp();
            string path = System.IO.Path.Combine(Folder, CopyFile(stamp, save.Id, false));
            Write(path, data, save.Time);
            SavedGame copy = Read(data);
            copy.Path = path;
            copy.Time = save.Time;
            copy.Stamp = stamp;
            copy.IsManaged = true;
            Copies.Add(copy);
            Sort();
        }

        /// <summary>All of the file or nothing, and never over another one.</summary>
        static void Write(string path, byte[] data, DateTime time)
        {
            string unfinished = WriteUnfinished(path, data, time);
            try
            {
                File.Move(unfinished, path);
            }
            finally
            {
                File.Delete(unfinished);
            }
        }

        /// <summary>The complete file under a name nobody else has.</summary>
        static string WriteUnfinished(string path, byte[] data, DateTime time)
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
                return unfinished;
            }
            catch
            {
                File.Delete(unfinished);
                throw;
            }
        }

        /// <summary>Deletes a file only if it still holds what was read from it.</summary>
        static bool DeleteSame(string path, string id)
        {
            using (var file = SameFile.Hold(path, id))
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
            List<SavedGame> free = Managed.Where(c => !c.IsKept && !Slots.Any(s => s != null && s.Id == c.Id)).OrderBy(c => c.Stamp).ThenBy(c => c.Path, StringComparer.Ordinal).ToList();
            for (int i = 0; i + 1 < free.Count && left > MaxCopies; i++)
                try
                {
                    // Asked again each time: reading many copies takes a while, and the game can be started meanwhile.
                    if (IsGameRunning = game.IsRunning())
                        return;
                    if (!DeleteSame(free[i].Path, free[i].Id))
                        continue;
                    Copies.Remove(free[i]);
                    left--;
                }
                catch (Exception error) when (error is IOException || error is UnauthorizedAccessException) { }
        }

        /// <summary>Puts a copy into a slot. The game that was there is among the copies before it is replaced, and stays there.</summary>
        public void PutInSlot(SavedGame copy, int slot) => PutInSlot(copy, slot, null);

        /// <summary>
        /// The same. A file that is no saved game is only replaced if the player agreed to it: unknown is what SlotIds said when they
        /// were asked. It is kept among the copies as it is, and nothing is cleaned up until the player deletes it there.
        /// </summary>
        public void PutInSlot(SavedGame copy, int slot, string unknown)
        {
            if (game.IsRunning())
                throw new IOException("Close the game first. It would not notice the change, and could save over it.");
            // Read again: the game may have saved since the page was drawn. Nothing is cleaned up here, as it could be this very copy.
            string path = copy.Path;
            Load(false);
            SavedGame now = Copies.FirstOrDefault(c => c.Path == path);
            if (now == null || now.Id != copy.Id)
                throw new IOException("This copy is gone or was changed. Choose it again.");
            if (now.Fault != "")
                throw new IOException("This saved game is not complete: " + now.Fault + ". The game could not load it, so the slot is left alone.");
            if (SlotStates[slot] == SlotState.Unreadable)
                throw new IOException("Slot " + (slot + 1) + " cannot be read now, so it is left alone. Close what else uses it and try again. " + SlotFaults[slot]);
            if (SlotIds[slot] != (unknown ?? ""))
                throw new IOException("Slot " + (slot + 1) + (unknown == null ? " holds a file that is not a whole saved game, so it is left alone. It is only replaced if you agree to it." : " was changed since you were asked, so it is left alone. Choose it again."));
            SavedGame old = Slots[slot];
            if (old != null && old.Id == now.Id && SlotStates[slot] != SlotState.Missing)
                return;
            // Read before the slot is held: then its file cannot be opened a second time.
            byte[] data = now.Data, damaged = old != null && SlotStates[slot] == SlotState.Damaged ? old.Data : null, strange = SlotIds[slot] == "" ? null : ReadSame(slotPaths[slot], SlotIds[slot]);
            string own = OwnFile(slot), unfinished = WriteUnfinished(own, data, now.Time);
            try
            {
                // From here on nobody else can write to the old file, rename or delete it.
                using (SameFile held = File.Exists(own) ? SameFile.Hold(own, old?.Id ?? (strange == null ? IdOf(EmptyGame) : SlotIds[slot])) : null)
                {
                    if (held == null && File.Exists(own))
                        throw new IOException("Slot " + (slot + 1) + " was changed just now, so it is left alone. Choose it again.");
                    SavedGame before = null;
                    // Nobody knows which game was in it, and its last good copy may be the oldest. So nothing is cleaned up until the
                    // player has looked: with a file in the slot again there is nothing else that says so.
                    if (SlotStates[slot] == SlotState.Missing)
                    {
                        Directory.CreateDirectory(Folder);
                        KeepDamaged(NoteOf(slot + 1), DateTime.Now);
                    }
                    if (strange != null)
                    {
                        Directory.CreateDirectory(Folder);
                        before = new SavedGame { Path = KeepDamaged(strange, File.GetLastWriteTime(slotPaths[slot])), Id = SlotIds[slot] };
                    }
                    if (old != null)
                    {
                        before = CopyOf(old);
                        if (before == null || IdOf(ReadFile(before.Path) ?? new byte[0]) != old.Id)
                            throw new IOException("The game in slot " + (slot + 1) + " could not be copied, so it is left alone.");
                        if (damaged != null)
                            KeepDamaged(damaged, old.Time);
                        // It leaves its slot now, so of the games in no slot it is the latest.
                        if (!before.IsKept && Managed.Any(c => c.Stamp > before.Stamp))
                            Rename(before, NextStamp(), false);
                    }
                    Exchange(held, own, unfinished, slot, before);
                }
            }
            finally
            {
                File.Delete(unfinished);
            }
            Load();
        }

        /// <summary>
        /// The old file steps aside and the new one takes the name. Neither ever goes over a file: if another program puts one there
        /// in between, that one stays in the slot, and the old one is brought back or kept among the copies.
        /// </summary>
        void Exchange(SameFile held, string own, string unfinished, int slot, SavedGame before)
        {
            string aside = null;
            if (held != null)
            {
                Directory.CreateDirectory(Folder);
                aside = System.IO.Path.Combine(Folder, DateTime.UtcNow.ToString(StampFormat, CultureInfo.InvariantCulture) + "-" + Mark(held.Id) + "-" + Guid.NewGuid().ToString("N").Substring(0, 8) + "-displaced.iff");
                held.Rename(aside);
            }
            try
            {
                File.Move(unfinished, own);
            }
            catch (Exception error) when (error is IOException || error is UnauthorizedAccessException)
            {
                bool isBack = held == null;
                try
                {
                    held?.Rename(own);
                    isBack = true;
                }
                catch (IOException) { }
                throw new IOException("Another program changed slot " + (slot + 1) + " at the same moment, so nothing was put into it." + (isBack ? "" : " What was in it before is among the copies.") + " " + error.Message);
            }
            // The slot has its game now, so nothing that goes wrong with the old file is a failure. It stays among the copies then, and
            // also if its copy, which was checked just before, went away.
            try
            {
                using (SameFile copy = before == null ? null : SameFile.Hold(before.Path, before.Id))
                    if (held != null && (before == null || copy != null))
                        held.Delete();
            }
            catch (Exception error) when (error is IOException || error is UnauthorizedAccessException) { }
        }

        /// <summary>A second copy of what is damaged and leaves its slot. Its good copy may be the oldest, so nothing goes while this one is there.</summary>
        string KeepDamaged(byte[] data, DateTime time)
        {
            string id = IdOf(data), path = Directory.GetFiles(Folder, "*-" + Mark(id) + "-damaged.iff").FirstOrDefault(f => IdOf(ReadFile(f) ?? new byte[0]) == id);
            if (path != null)
                return path;
            path = System.IO.Path.Combine(Folder, NextStamp().ToString(StampFormat, CultureInfo.InvariantCulture) + "-" + Mark(id) + "-damaged.iff");
            Write(path, data, time);
            return path;
        }

        /// <summary>Only the very file that was read: another one in its place keeps its name.</summary>
        void Rename(SavedGame copy, DateTime stamp, bool isKept)
        {
            string path = System.IO.Path.Combine(Folder, CopyFile(stamp, copy.Id, isKept));
            using (var file = SameFile.Hold(copy.Path, copy.Id))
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
            if (!DeleteSame(copy.Path, copy.Id))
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
        public readonly string Id;
        SameFile(FileStream file, string path, string id) { this.file = file; this.path = path; Id = id; }

        /// <summary>Null if the file is gone or holds something else.</summary>
        public static SameFile Hold(string path, string id)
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
            try
            {
                string found;
                using (SHA256 hash = SHA256.Create())
                    found = BitConverter.ToString(hash.ComputeHash(file)).Replace("-", "").ToLowerInvariant() + ":" + file.Length;
                if (found == id)
                    return new SameFile(file, path, id);
            }
            catch
            {
                file.Dispose();
                throw;
            }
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
