using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using Microsoft.Win32.SafeHandles;

namespace P2Launcher
{
    /// <summary>
    /// What is in a slot. Empty is the file for an empty slot that comes with the game. Missing is no file at all, which every
    /// installation has: then nobody knows what was in it. Unreadable is a file that Windows does not let us read.
    /// </summary>
    public enum SlotState { Game, Empty, Missing, Damaged, Unreadable }

    /// <summary>What was in a slot when somebody looked: which file it was read from, and its content. A slot is only changed for a player who saw just this.</summary>
    public sealed class SlotView
    {
        public readonly SlotState State;
        public readonly string Path, Id;
        public SlotView(SlotState state, string path, string id) { State = state; Path = path; Id = id; }
        public bool Is(SlotView other) => other != null && State == other.State && Id == other.Id && string.Equals(Path, other.Path, StringComparison.OrdinalIgnoreCase);
    }

    /// <summary>
    /// One at a time at the saved games: this launcher, another one, or the game. The patch waits for it before it lists and before it saves
    /// games, see Mod_Saves.cpp. Windows gives it back when a program ends, however it ends.
    /// </summary>
    sealed class Turn : IDisposable
    {
        Mutex mutex;
        /// <summary>Null if somebody else has it all this time (ms).</summary>
        public static Turn Take(int wait)
        {
            Mutex mutex = null;
            try
            {
                mutex = new Mutex(false, @"Local\Privateer 2 saved games");
                if (mutex.WaitOne(wait))
                    return new Turn { mutex = mutex };
            }
            catch (AbandonedMutexException) { return new Turn { mutex = mutex }; }
            catch (Exception error) when (error is IOException || error is UnauthorizedAccessException || error is WaitHandleCannotBeOpenedException) { }
            mutex?.Dispose();
            return null;
        }
        public void Dispose()
        {
            mutex?.ReleaseMutex();
            mutex?.Dispose();
            mutex = null;
        }
    }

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
        // What was in a slot and was no complete game, or a note. While there is one, nothing is cleaned up. The patch has the same test (Is_Named).
        const string DamagedEnd = "-damaged.iff";
        // Shown as well, but never cleaned up: copies of builds 52 and 53, those of a recovery start, and what stepped aside in Exchange.
        static readonly Regex OtherName = new Regex(@"\A[0-9]{8}-[0-9]{6}(-[0-9]+)?(-keep)?\.iff\z|\A[0-9]{8}-[0-9]{6}-[0-9a-f]{16}(-recovery|-[0-9a-f]{8}-displaced)\.iff\z", RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);

        // Mod_Saves.cpp writes it when it cannot keep what is in a slot, as a "-damaged" file or, if that fails, beside the slots.
        const string NoteStart = "Privateer 2 backup protection";
        // In the mark of a slot, before what was in it when it was last seen.
        const string LastSeen = "Last seen in it: ";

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
        /// <summary>What is in each slot now, to give back to PutInSlot.</summary>
        public readonly SlotView[] Views = new SlotView[SlotCount];
        /// <summary>For a file in a slot that is no saved game: what is in it. It is only replaced if the player agrees.</summary>
        public readonly string[] SlotIds = new string[SlotCount];
        /// <summary>Slots whose backups have to be protected, but nothing could be written. Tried again each time, and nothing is cleaned up until it works.</summary>
        readonly bool[] isOwed = new bool[SlotCount];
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

        bool IsFolderApart => !string.Equals(game.DataFolder, game.Folder, StringComparison.OrdinalIgnoreCase);

        // The game reads these on the way to its menu. Check the same fallback files that it
        // will read. A preflight must not create backups, advance slot records or prune copies.
        internal string StartupProblem()
        {
            for (int slot = 0; slot < SlotCount; slot++)
            {
                byte[] data = ReadSlot(slot, out string path);
                if (data != null && (data.SequenceEqual(EmptyGame) ||
                    (data.Length >= 28 && (Tag(data, 0) != "FORM" || Big(data, 4) + 8 <= data.Length))))
                    continue;
                return "Slot " + (slot + 1) + " (" + System.IO.Path.GetFileName(path) + ") " +
                    (data == null ? "is missing" : "is cut off") +
                    ". Open Saves to restore a copy, or repair the game files after backing up your saves.";
            }
            return "";
        }

        string MarkFile(int slot) => System.IO.Path.Combine(Folder, "slot-" + (slot + 1) + "-has-its-own-file.txt");

        /// <summary>The whole text of a mark. The patch has the same, see Mod_Saves.cpp.</summary>
        static string MarkOf(int slot, string id) => "Privateer 2: slot " + (slot + 1) + " has a file of its own in the folder above this one.\r\nIf that file is missing, no backup is cleaned up while this one is here. Delete this one if the slot needs no file of its own any more.\r\n" + LastSeen + id + "\r\n";

        /// <summary>
        /// Every slot that has had a file of its own has a mark among the copies, which says what was in it when it was last seen. So a file
        /// that is lost is not taken for a slot that was never used, whose file is still in the game's folder, and a game that is gone from
        /// its slot without having been saved over is noticed. False if there is no mark. The id is empty if the mark is of build 58.
        /// </summary>
        bool ReadMark(int slot, out string id)
        {
            byte[] data = ReadFile(MarkFile(slot));
            id = "";
            if (data == null)
                return false;
            Match match = Regex.Match(Encoding.ASCII.GetString(data), LastSeen + @"([0-9a-f]{64}:[0-9]+)\r\n\z", RegexOptions.CultureInvariant);
            if (match.Success && data.SequenceEqual(Encoding.ASCII.GetBytes(MarkOf(slot, match.Groups[1].Value))))
                id = match.Groups[1].Value;
            return true;
        }

        void WriteMark(int slot, string id, string previous)
        {
            Directory.CreateDirectory(Folder);
            string path = MarkFile(slot);
            byte[] data = Encoding.ASCII.GetBytes(MarkOf(slot, id));
            if (previous == null)
            {
                Write(path, data, DateTime.Now);
                return;
            }
            // Build 58's entire marker ends just before the LastSeen line.
            string expected = MarkOf(slot, previous);
            if (previous == "")
                expected = expected.Substring(0, expected.Length - LastSeen.Length - 2);
            byte[] old = Encoding.ASCII.GetBytes(expected);
            if (!old.SequenceEqual(ReadFile(path) ?? new byte[0]))
                throw new IOException(System.IO.Path.GetFileName(path) + " is another file.");
            string unfinished = WriteUnfinished(path, data, DateTime.Now);
            try
            {
                // Verify the actual displaced file too. Keep unexpected bytes even if
                // the name changed hands between the read and the atomic replacement.
                string aside = unfinished + ".previous";
                File.Replace(unfinished, path, aside);
                if (!DeleteSame(aside, IdOf(old)))
                    throw new IOException("The slot marker changed. Its previous contents are in " + aside);
            }
            finally
            {
                File.Delete(unfinished);
            }
        }

        /// <summary>
        /// Keeps the backups from being cleaned up until the player has looked, also after a restart: with what is in the slot if it is
        /// damaged, else with a note, among the copies or beside the slots. If neither can be written it is remembered here and tried again.
        /// </summary>
        void Protect(int slot, byte[] damaged)
        {
            byte[] data = damaged ?? NoteOf(slot + 1);
            try
            {
                Directory.CreateDirectory(Folder);
                string path = KeepDamaged(data, DateTime.Now);
                if (Copies.All(c => c.Path != path))
                {
                    Copies.Add(Entry(path, data));
                    Sort();
                }
                isOwed[slot] = false;
            }
            catch (Exception error) when (error is IOException || error is UnauthorizedAccessException)
            {
                try
                {
                    string beside = NoteFile(slot + 1);
                    if (!IsNoteOf(slot + 1, ReadFile(beside)))
                        Write(beside, NoteOf(slot + 1), DateTime.Now);
                    isOwed[slot] = false;
                }
                catch (Exception second) when (second is IOException || second is UnauthorizedAccessException) { isOwed[slot] = true; }
            }
            if (Unsure == "" || isOwed[slot])
                Unsure = isOwed[slot] ? "the backups of slot " + (slot + 1) + " cannot be protected: Windows does not let the launcher write to the folder of saved games. This is only known until you close the launcher, so copy the folder \"saves\" to another place first" : "slot " + (slot + 1) + " was not as it should be when it was looked at";
        }

        /// <summary>Reads everything, and first copies the games in the slots that have no copy yet.</summary>
        public void Load() => Load(true);

        void Load(bool isCleaning)
        {
            Turn turn = Turn.Take(3000);
            try
            {
                IsGameRunning = game.IsRunning();
                // The running game looks after its slots itself, and may need its turn.
                if (IsGameRunning)
                    turn?.Dispose();
                LoadCopies();
                for (int slot = 0; slot < SlotCount; slot++)
                    if (isOwed[slot])
                        Protect(slot, null);
                var marks = new string[SlotCount];
                for (int slot = 0; slot < SlotCount; slot++)
                    marks[slot] = LoadSlot(slot);
                if (!IsGameRunning && turn != null)
                    CheckMarks(marks);
                else
                    RecordFirstUse(marks);
                string numbers(Func<int, bool> which) => string.Join(" and ", Enumerable.Range(0, SlotCount).Where(which).Select(i => (i + 1).ToString()));
                string gone = numbers(i => SlotStates[i] == SlotState.Missing), faults = numbers(i => SlotFaults[i] != "" && SlotStates[i] != SlotState.Missing);
                if (gone + faults != "" && !isOwed.Contains(true))
                    Unsure = (gone == "" ? "" : "the file of slot " + gone + " is missing") + (gone == "" || faults == "" ? "" : ", and ") + (faults == "" ? "" : "slot " + faults + " cannot be read as a complete saved game");
                // Only the running game knows of a slot it saved over when it could not write a note. So until it is closed nothing goes.
                if (!(IsGameRunning |= game.IsRunning()) && isCleaning && turn != null)
                    DropOldest();
                foreach (SavedGame copy in Copies)
                    copy.InSlots.AddRange(Slots.Where(s => s != null && s.Id == copy.Id).Select(s => s.Slot));
            }
            finally
            {
                turn?.Dispose();
            }
        }

        /// <summary>
        /// Reads one slot. If its file is missing or damaged, that is written down at once: the next time another file may be there, and
        /// nothing else would say that the last good copy of this slot may be the oldest one. Gives what the mark says was in it, null without a mark.
        /// </summary>
        string LoadSlot(int slot)
        {
            Slots[slot] = null;
            SlotFaults[slot] = SlotIds[slot] = "";
            SlotStates[slot] = SlotState.Unreadable;
            Views[slot] = new SlotView(SlotState.Unreadable, OwnFile(slot), "");
            byte[] data;
            string path, mark = null;
            bool isLost;
            try
            {
                if (ReadMark(slot, out string last))
                    mark = last;
                data = ReadSlot(slot, out path);
                isLost = data == null || (mark != null && path != OwnFile(slot));
            }
            catch (Exception error) when (error is IOException || error is UnauthorizedAccessException)
            {
                SlotFaults[slot] = error.Message;
                if (mark == null)
                    Protect(slot, null);
                return mark;
            }
            string id = data == null ? "" : IdOf(data);
            string fault = data == null || data.SequenceEqual(EmptyGame) ? "" : FindFault(data);
            SlotStates[slot] = isLost ? SlotState.Missing : data.SequenceEqual(EmptyGame) ? SlotState.Empty : fault == "" ? SlotState.Game : SlotState.Damaged;
            SlotFaults[slot] = isLost ? "its file " + System.IO.Path.GetFileName(path) + " is missing" + (data == null ? "" : " from your own folder") : fault;
            Views[slot] = new SlotView(SlotStates[slot], path, id);
            if (SlotStates[slot] == SlotState.Missing || SlotStates[slot] == SlotState.Damaged)
                Protect(slot, isLost ? null : data);
            if (data == null || data.SequenceEqual(EmptyGame))
                return mark;
            Slots[slot] = Read(data);
            if (Slots[slot] == null)
            {
                SlotIds[slot] = id;
                return mark;
            }
            Slots[slot].Slot = slot;
            Slots[slot].Path = path;
            Slots[slot].Time = File.GetLastWriteTime(path);
            if (CopyOf(Slots[slot]) == null)
                WriteCopy(Slots[slot], data);
            return mark;
        }

        // Even while a game has the turn, remember a game we actually saw. Create only:
        // never update another writer's record or prune until we have the turn and the game is closed.
        void RecordFirstUse(string[] marks)
        {
            for (int slot = 0; slot < SlotCount; slot++)
            {
                SlotView view = Views[slot];
                if (view.Path != OwnFile(slot) ||
                    (view.State != SlotState.Game && !(view.State == SlotState.Empty && IsFolderApart)))
                    continue;
                if (marks[slot] != null)
                {
                    // A second replacement could otherwise lose the game just copied in LoadSlot.
                    // Let the owner of the turn update its own record. Protect the history meanwhile.
                    if (view.State == SlotState.Game && marks[slot] != view.Id)
                        Protect(slot, null);
                    continue;
                }
                try
                {
                    Directory.CreateDirectory(Folder);
                    Write(MarkFile(slot), Encoding.ASCII.GetBytes(MarkOf(slot, view.Id)), DateTime.Now);
                }
                catch (Exception error) when (error is IOException || error is UnauthorizedAccessException)
                {
                    // The running game can win the create. Only its exact observation counts.
                    try
                    {
                        if (ReadMark(slot, out string current) && current == view.Id)
                            continue;
                    }
                    catch (Exception retry) when (retry is IOException || retry is UnauthorizedAccessException) { }
                    Protect(slot, null);
                }
            }
        }

        /// <summary>
        /// Compares every slot with its mark. If another game is in it now, and the one from before was not put aside when it was replaced,
        /// something else changed the slot: the copy of that one counts as replaced now, as if it had been saved over. If more than one
        /// is gone at once and there is no room for them all, nothing is cleaned up until the player has looked. Then the marks are brought
        /// up to date. A mark that cannot be written is no reason to call the slot unreadable, but the backups need another protection.
        /// </summary>
        void CheckMarks(string[] marks)
        {
            // Count distinct displaced games from one snapshot. The newest one is also at
            // risk if another is promoted. Changing stamps during discovery made order matter.
            var gone = new Dictionary<string, int>();
            for (int slot = 0; slot < SlotCount; slot++)
            {
                SlotView now = Views[slot];
                if (now.Path != OwnFile(slot) || (now.State != SlotState.Game && now.State != SlotState.Empty) || now.Id == marks[slot])
                    continue;
                try
                {
                    string id = marks[slot];
                    if (!string.IsNullOrEmpty(id) && !gone.ContainsKey(id) && Displaced(id) != null)
                        gone.Add(id, slot);
                }
                catch (Exception error) when (error is IOException || error is UnauthorizedAccessException) { Protect(slot, null); }
            }
            if (gone.Count > 1 && ManagedCount > MaxCopies)
            {
                foreach (int slot in gone.Values)
                    Protect(slot, null);
            }
            // The notes stop pruning now. The stamps still matter when the player clears the notes.
            foreach (var item in gone)
            {
                try
                {
                    SavedGame copy = Displaced(item.Key);
                    if (copy != null && Managed.Any(c => c != copy && !c.IsKept && c.Stamp >= copy.Stamp && !Slots.Any(s => s != null && s.Id == c.Id)))
                        Rename(copy, NextStamp(), false);
                }
                catch (Exception error) when (error is IOException || error is UnauthorizedAccessException) { Protect(item.Value, null); }
            }
            for (int slot = 0; slot < SlotCount; slot++)
            {
                SlotView now = Views[slot];
                if (now.Path != OwnFile(slot) || (now.State != SlotState.Game && now.State != SlotState.Empty) || now.Id == marks[slot] || isOwed[slot])
                    continue;
                // An empty slot that never had a game needs none, except where its file tells it from the one in the game's folder.
                if (now.State == SlotState.Empty && marks[slot] == null && !IsFolderApart)
                    continue;
                try
                {
                    WriteMark(slot, now.Id, marks[slot]);
                }
                catch (Exception error) when (error is IOException || error is UnauthorizedAccessException)
                {
                    Protect(slot, null);
                    if (!isOwed[slot])
                        Unsure = "it cannot be written down that slot " + (slot + 1) + " is used: " + error.Message.TrimEnd('.');
                }
            }
        }

        SavedGame Displaced(string id)
        {
            if (Slots.Any(s => s != null && s.Id == id) || Copies.Any(c => c.Id == id && (c.IsKept || c.Path.EndsWith("-recovery.iff", StringComparison.OrdinalIgnoreCase))))
                return null;
            return Managed.Where(c => c.Id == id).OrderByDescending(c => c.Stamp).FirstOrDefault();
        }

        /// <summary>The managed copy of a game. Only that one counts as a copy.</summary>
        public SavedGame CopyOf(SavedGame save) => Managed.FirstOrDefault(c => c.Id == save.Id);

        static string Mark(string id) => id.Substring(0, 16);

        /// <summary>
        /// True if a file with this name stops the clean-up: a copy's name, small letters and a real date included, with "-damaged" at its end.
        /// Any other name, also one that only has something before it, is a file of the player's. So a file with such a name must never count
        /// as the protection that is needed. The patch has the same test.
        /// </summary>
        public static bool IsProtection(string name) => name.EndsWith(DamagedEnd, StringComparison.OrdinalIgnoreCase) && ReadName(name.Substring(0, name.Length - DamagedEnd.Length) + ".iff", out _, out _, out bool isKept) && !isKept;

        static bool ReadName(string name, out DateTime stamp, out string mark, out bool isKept)
        {
            Match match = CopyName.Match(name);
            stamp = default(DateTime);
            mark = match.Groups[2].Value;
            isKept = match.Groups[3].Success;
            return match.Success && DateTime.TryParseExact(match.Groups[1].Value, StampFormat, CultureInfo.InvariantCulture, DateTimeStyles.AssumeUniversal | DateTimeStyles.AdjustToUniversal, out stamp) && stamp.Year >= 1980;
        }

        /// <summary>True if the file is a copy that the patch or the launcher made: its name is exactly like theirs and says what is in it.</summary>
        public static bool IsManagedCopy(string name, byte[] data, out DateTime stamp) => ReadName(name, out stamp, out string mark, out _) && mark == Mark(IdOf(data));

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

        // Proton can still list our renamed file for a moment after closing its last handle.
        // Keep a single retry budget for the whole scan, even with many unreadable files.
        static byte[] ReadCopy(string path, ref int retries)
        {
            for (;;)
            {
                try { return ReadFile(path); }
                catch (IOException) when (retries > 0 && path.EndsWith("-displaced.iff", StringComparison.OrdinalIgnoreCase))
                {
                    retries--;
                    Thread.Sleep(25);
                }
            }
        }

        void LoadCopies()
        {
            Copies.Clear();
            Unsure = "";
            MoveNotes();
            if (!Directory.Exists(Folder))
                return;
            int retries = 4;
            foreach (string path in Directory.GetFiles(Folder, "*.iff"))
            {
                string name = System.IO.Path.GetFileName(path);
                bool isDamaged = IsProtection(name);
                if (isDamaged && Unsure == "")
                    Unsure = "what was in a damaged slot is still among the copies";
                if (!isDamaged && !CopyName.IsMatch(name) && !OtherName.IsMatch(name))
                    continue;
                SavedGame save = null;
                try
                {
                    byte[] data = ReadCopy(path, ref retries);
                    save = Read(data);
                    if (save == null && isDamaged && data != null)
                        save = Entry(path, data);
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

        /// <summary>A protection as the list shows it.</summary>
        static SavedGame Entry(string path, byte[] data)
        {
            SavedGame save = Read(data) ?? new SavedGame { Id = IdOf(data), IsNote = IsNote(data), Fault = FindFault(data), Name = IsNote(data) ? "Backup protection" : "Damaged file", Place = "Unknown", Ship = "Unknown", Rating = "Unknown" };
            save.Path = path;
            save.Time = File.GetLastWriteTime(path);
            return save;
        }

        void Sort() => Copies.Sort((a, b) => a.Time != b.Time ? b.Time.CompareTo(a.Time) : a.Stamp != b.Stamp ? b.Stamp.CompareTo(a.Stamp) : string.CompareOrdinal(b.Path, a.Path));

        /// <summary>The whole text of a note. The patch has the same, see Mod_Saves.cpp.</summary>
        static byte[] NoteOf(int slot) => NoteOf(slot, "was missing or damaged, was changed by something else, or could not be read or copied.");

        static byte[] NoteOf(int slot, string why) => Encoding.ASCII.GetBytes(NoteStart + "\r\nSlot " + slot + " " + why + "\r\nThe oldest backup may be its only good one, so no backup is cleaned up while this file is here.\r\n");

        /// <summary>The note of this slot, to the byte: the one from above, or that of builds 55 to 58.</summary>
        static bool IsNoteOf(int slot, byte[] data) => data != null && (data.SequenceEqual(NoteOf(slot)) || data.SequenceEqual(NoteOf(slot, "was saved over while it could not be read or copied.")));

        string NoteFile(int slot) => System.IO.Path.Combine(game.DataFolder, "p2_dark_en_protect_" + slot + ".txt");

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
                string path = NoteFile(slot);
                try
                {
                    byte[] data = ReadFile(path);
                    if (data == null)
                        continue;
                    bool isNote = IsNoteOf(slot, data);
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

        void NotWhileRunning()
        {
            if (IsGameRunning |= game.IsRunning())
                throw new IOException("Close the game first. It would not notice the change, and could save over it. Nothing was changed.");
        }

        /// <summary>The same for a slot that is as this list last saw it. Not a file that is no saved game: that needs the player's consent.</summary>
        public void PutInSlot(SavedGame copy, int slot) => PutInSlot(copy, slot, Views[slot], false);

        /// <summary>
        /// Puts a copy into a slot. The game that was there is among the copies before it is replaced, and stays there. A file that is no
        /// saved game is only replaced if the player agreed to it; it is kept among the copies as it is. seen is what Views said when the
        /// player chose the slot: if anything else is in it now, or the file is somewhere else, it is left alone and has to be chosen again.
        /// After a refusal nothing is cleaned up that could have been the game of that slot.
        /// </summary>
        public void PutInSlot(SavedGame copy, int slot, SlotView seen, bool isAgreed)
        {
            using (Turn turn = Turn.Take(3000))
            {
                if (turn == null)
                    throw new IOException("The game or another launcher is busy with the saved games, so nothing was changed. Try again.");
                IsGameRunning = false;
                NotWhileRunning();
                // Read again: something may have changed since the page was drawn. Nothing is cleaned up here, as it could be this very copy.
                string path = copy.Path;
                Load(false);
                // Reading many copies takes a while. If the game was seen at any time since, it may have read the slot already.
                NotWhileRunning();
                SlotView view = Views[slot];
                if (!view.Is(seen))
                {
                    Protect(slot, null);
                    throw new IOException("Slot " + (slot + 1) + " was changed since you chose it, so it is left alone. Look at it again, then choose again.");
                }
                SavedGame now = Copies.FirstOrDefault(c => c.Path == path);
                if (now == null || now.Id != copy.Id)
                    throw new IOException("This copy is gone or was changed. Choose it again.");
                if (now.Fault != "")
                    throw new IOException("This saved game is not complete: " + now.Fault + ". The game could not load it, so the slot is left alone.");
                if (view.State == SlotState.Unreadable)
                    throw new IOException("Slot " + (slot + 1) + " cannot be read now, so it is left alone. Close what else uses it and try again. " + SlotFaults[slot]);
                if (SlotIds[slot] != "" && !isAgreed)
                    throw new IOException("Slot " + (slot + 1) + " holds a file that is not a whole saved game, so it is left alone. It is only replaced if you agree to it.");
                if (view.State != SlotState.Missing && view.State != SlotState.Damaged && view.Id == now.Id)
                    return;
                // Read before the slot is held: then its file cannot be opened a second time.
                SavedGame old = Slots[slot], before = null;
                bool isUnsure = view.State == SlotState.Missing || view.State == SlotState.Damaged;
                byte[] data = now.Data, kept = view.State == SlotState.Damaged ? ReadSame(view.Path, view.Id) : isUnsure ? NoteOf(slot + 1) : null;
                string own = OwnFile(slot), unfinished = WriteUnfinished(own, data, now.Time);
                try
                {
                    // From here on nobody else can write to the old file, rename or delete it.
                    using (SameFile held = File.Exists(own) ? SameFile.Hold(own, view.Id) : null)
                    {
                        // Nothing was there, or something else is there now.
                        if ((held == null && File.Exists(own)) || (held != null && view.State == SlotState.Missing) || (held == null && view.Path == own && view.State != SlotState.Missing))
                        {
                            Protect(slot, null);
                            throw new IOException("Slot " + (slot + 1) + " was changed just now, so it is left alone. Look at it again, then choose again.");
                        }
                        // With a whole game in the slot nothing else says that its last good copy may be the oldest. So this has to be on
                        // the disk, under a name that stops the clean-up, before the slot is touched.
                        if (isUnsure)
                        {
                            Directory.CreateDirectory(Folder);
                            string protection = KeepDamaged(kept, view.State == SlotState.Damaged ? File.GetLastWriteTime(view.Path) : DateTime.Now);
                            if (!IsProtection(System.IO.Path.GetFileName(protection)) || IdOf(ReadFile(protection) ?? new byte[0]) != IdOf(kept))
                                throw new IOException("The backups of slot " + (slot + 1) + " could not be protected, so it is left alone.");
                            before = new SavedGame { Path = protection, Id = IdOf(kept) };
                        }
                        if (old != null)
                        {
                            before = CopyOf(old);
                            if (before == null || IdOf(ReadFile(before.Path) ?? new byte[0]) != old.Id)
                                throw new IOException("The game in slot " + (slot + 1) + " could not be copied, so it is left alone.");
                        }
                        // The last thing before the slot is touched. A game that is started after this waits for its turn before it reads one.
                        NotWhileRunning();
                        Exchange(held, own, unfinished, slot, before);
                    }
                    // It left its slot, so of the games in no slot it is the latest. If this fails its mark says so the next time.
                    if (old != null && !before.IsKept && before.IsManaged && Managed.Any(c => c.Stamp > before.Stamp))
                        try
                        {
                            Rename(before, NextStamp(), false);
                        }
                        catch (Exception error) when (error is IOException || error is UnauthorizedAccessException) { }
                }
                finally
                {
                    File.Delete(unfinished);
                }
                Load();
            }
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
                Protect(slot, null);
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

        /// <summary>
        /// A second copy of what is damaged. Its good copy may be the oldest, so nothing goes while this one is there. One that is there already
        /// is only good enough if its name stops the clean-up too: the player may have renamed it.
        /// </summary>
        string KeepDamaged(byte[] data, DateTime time)
        {
            string id = IdOf(data), path = Directory.GetFiles(Folder, "*-" + Mark(id) + DamagedEnd).FirstOrDefault(f => IsProtection(System.IO.Path.GetFileName(f)) && IdOf(ReadFile(f) ?? new byte[0]) == id);
            if (path != null)
                return path;
            path = System.IO.Path.Combine(Folder, NextStamp().ToString(StampFormat, CultureInfo.InvariantCulture) + "-" + Mark(id) + DamagedEnd);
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
        readonly SafeFileHandle handle;
        readonly string path;
        public readonly string Id;
        SameFile(FileStream file, SafeFileHandle handle, string path, string id) { this.file = file; this.handle = handle; this.path = path; Id = id; }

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
            FileStream file = null;
            bool held = false;
            try
            {
                file = new FileStream(handle, FileAccess.Read);
                string found;
                using (SHA256 hash = SHA256.Create())
                    found = BitConverter.ToString(hash.ComputeHash(file)).Replace("-", "").ToLowerInvariant() + ":" + file.Length;
                if (found != id)
                    return null;
                var match = new SameFile(file, handle, path, id);
                held = true;
                return match;
            }
            finally
            {
                if (!held)
                {
                    try { file?.Dispose(); }
                    finally { handle.Dispose(); }
                }
            }
        }

        static IOException Problem(int error, string path) => new IOException(System.IO.Path.GetFileName(path) + ": " + new System.ComponentModel.Win32Exception(error).Message);

        public bool Delete()
        {
            if (!SetFileInformationByHandle(handle, DispositionInfo, new byte[] { 1 }, 1))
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
            if (!SetFileInformationByHandle(handle, RenameInfo, info, info.Length))
                throw Problem(Marshal.GetLastWin32Error(), path);
        }

        public void Dispose()
        {
            // Close the native handle before rescanning even on runtimes that only borrow
            // a supplied SafeFileHandle for the stream. Disposing that same handle twice is safe.
            try { file.Dispose(); }
            finally { handle.Dispose(); }
        }
    }
}
