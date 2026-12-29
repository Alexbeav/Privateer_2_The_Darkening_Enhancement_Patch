using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.IO;
using System.Linq;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text.RegularExpressions;
using System.Threading;
using P2Launcher;

namespace P2Setup
{
    // Review and installation use the same path and disk calculation.
    public sealed class CopyPlan
    {
        public string Destination { get; }
        public long Required { get; }
        public long Free { get; }
        public string Space => $"About {Size(Required)} required   ·   {Size(Free)} available on {Destination.Substring(0, 2)}";
        public bool Fits => Free >= Required;
        public static string Size(long bytes) => bytes >= 1L << 30 ? $"{bytes / 1073741824d:N2} GiB" : $"{bytes / 1048576d:N1} MiB";

        readonly Copy source;
        public string Client { get; }
        public bool Integrated => Client != null;
        static string RegisteredClient(Copy selected)
        {
            var match = Storefront.At(selected.Folder);
            if (match == null || match.Store != selected.Store)
                throw new IOException("The store no longer identifies this game folder. Scan again.");
            return match.Client;
        }
        const string InvalidFolder = "Use a new or empty local folder for the playable copy.";
        static readonly StringComparison IgnoreCase = StringComparison.OrdinalIgnoreCase;

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        static extern bool GetDiskFreeSpace(string root, out uint sectors, out uint bytes, out uint free, out uint total);

        static bool Within(string path, string folder) =>
            path.Equals(folder, IgnoreCase) || path.StartsWith(folder + "\\", IgnoreCase);

        static string CheckTarget(Copy source, string input)
        {
            string raw = (input ?? "").Trim().Trim('"').Replace('/', '\\').TrimEnd('\\');
            if (raw.Length < 4 || raw.IndexOf(':', 2) >= 0)
                throw new IOException(InvalidFolder);
            foreach (string part in raw.Substring(3).Split('\\'))
                if (part.Length == 0 || part.EndsWith(".") || part.EndsWith(" ") ||
                    part.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0 ||
                    Regex.IsMatch(part, @"^(?:CON|NUL|AUX|PRN|COM[1-9]|LPT[1-9])(?:\.|$)", RegexOptions.IgnoreCase))
                    throw new IOException(InvalidFolder);
            string target = Discovery.Local(raw);
            if (target.Length > 130)
                throw new IOException("Choose a shorter location to leave room for the backup and controller profiles.");
            string original = source.Folder;
            if (Path.GetFileName(original).Equals("Windows", IgnoreCase))
                original = Path.GetDirectoryName(original);
            if (Within(target, original) || Within(source.Folder, target))
                throw new IOException("Choose a separate folder outside the original game.");
            for (var dir = new DirectoryInfo(target); dir != null; dir = dir.Parent)
            {
                if (File.Exists(dir.FullName)) throw new IOException(InvalidFolder);
                if (!dir.Exists) continue;
                SourceFiles.Plain(dir.FullName);
                if (File.Exists(Path.Combine(dir.FullName, "DARK.EXE")) ||
                    File.Exists(Path.Combine(dir.FullName, @"Windows\DARK.EXE")))
                    throw new IOException("Choose a destination outside existing game installations.");
            }
            if (Directory.Exists(target) && Directory.EnumerateFileSystemEntries(target).Any())
                throw new IOException("This folder already contains files. Choose a new or empty folder.");
            return target;
        }

        public CopyPlan(Copy selected, string input) : this(selected, input, false) { }

        internal CopyPlan(Copy selected, string input, bool integrated)
        {
            if (selected == null || !selected.CanInstall || selected.Inventory == null)
                throw new InvalidOperationException("Check the original game first.");
            source = selected;
            Client = integrated ? RegisteredClient(selected) : null;
            Destination = integrated ? source.Folder : CheckTarget(source, input);
            string root = Path.GetPathRoot(Destination);
            if (!GetDiskFreeSpace(root, out uint sectors, out uint bytes, out _, out _))
                throw new Win32Exception(Marshal.GetLastWin32Error());
            long unit = (long)sectors * bytes;
            long Disk(long size) => checked((size + unit - 1) / unit * unit);
            // Old DLLs move into the rollback folder. Player settings are duplicated there.
            long total = Package.FileSizes.Value.Sum(Disk);
            string staging = Path.Combine(Path.GetDirectoryName(Destination), "P2-" + new string('0', 16));
            string longer = !integrated && staging.Length > Destination.Length ? staging : Destination;
            foreach (var item in source.Inventory.Files)
            {
                if (Path.Combine(longer, item.Key).Length >= 245 ||
                    (item.Key.StartsWith("controllers\\", IgnoreCase) &&
                     Path.Combine(longer, Package.Backup + "-unfinished-00000000", @"settings\game folder", item.Key).Length >= 248))
                    throw new IOException("Choose a shorter location to fit " + item.Key + ".");
                long size = Disk(item.Value.Length);
                if (!integrated || item.Key.Equals("p2den.dll", IgnoreCase) || item.Key.Equals("WAIL32.dll", IgnoreCase)) total += size;
                if (item.Key.StartsWith("controllers\\", IgnoreCase) ||
                    item.Key.StartsWith("p2_dark_en", IgnoreCase) && !item.Key.EndsWith(".md", IgnoreCase))
                    total += size;
            }
            if (integrated)
            {
                // In-place setup also keeps the previous patch/launcher and roaming input settings.
                foreach (string name in Package.FileNames.Value)
                {
                    var existing = new FileInfo(Path.Combine(Destination, name));
                    if (existing.Exists && !source.Inventory.Files.ContainsKey(name))
                        total += Disk(existing.Length);
                }
                string roaming = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "p2_dark_en");
                foreach (string folder in new[] { roaming, Destination })
                {
                    if (!Directory.Exists(folder)) continue;
                    SourceFiles.CheckParents(folder);
                    if (folder == roaming)
                        foreach (string name in new[] { "p2_dark_en.ini", "p2_dark_en_keys.dat", "p2_dark_en_ingame.ini" })
                        {
                            var f = new FileInfo(Path.Combine(folder, name));
                            if (f.Exists) { SourceFiles.Plain(f.FullName); total += Disk(f.Length); }
                        }
                    string profiles = Path.Combine(folder, "controllers");
                    if (!Directory.Exists(profiles)) continue;
                    var pending = new Stack<string>();
                    pending.Push(profiles);
                    while (pending.Count > 0)
                    {
                        string dir = pending.Pop();
                        SourceFiles.Plain(dir);
                        foreach (string f in Directory.EnumerateFiles(dir))
                        {
                            SourceFiles.Plain(f);
                            if (folder == roaming || !source.Inventory.Files.ContainsKey(f.Substring(folder.Length + 1)))
                                total += Disk(new FileInfo(f).Length);
                        }
                        foreach (string sub in Directory.EnumerateDirectories(dir)) pending.Push(sub);
                    }
                }
            }
            Required = checked(total + 64 * unit + 1024 * 1024);
            Free = new DriveInfo(root).AvailableFreeSpace;
        }

        public string Install(IProgress<long> progress, CancellationToken cancel)
        {
            foreach (string name in new[] { "DARK", "P2Launcher" })
                foreach (var p in Process.GetProcessesByName(name))
                    using (p)
                        if (!p.HasExited && string.Equals(Path.GetDirectoryName(p.MainModule.FileName), source.Folder, IgnoreCase))
                            throw new IOException("Close the game and launcher in the original folder first.");
            Copy current = Discovery.Check(source.Folder, source.Store);
            if (!current.CanInstall) throw new IOException(current.Message);
            if (!current.Folder.Equals(source.Folder, IgnoreCase) || !current.Inventory.SameAs(source.Inventory))
                throw new IOException("The original files changed after review. Check the game again.");
            var fresh = new CopyPlan(current, Destination, Integrated);
            if (Integrated && fresh.Client != Client)
                throw new IOException("The registered store changed after review. Scan again.");
            if (!fresh.Fits) throw new IOException("Insufficient disk space. " + fresh.Space);
            cancel.ThrowIfCancellationRequested();

            if (Integrated)
                return Package.Apply(Destination, false, true);

            string parent = Path.GetDirectoryName(Destination);
            Directory.CreateDirectory(parent);
            CheckTarget(current, Destination);
            string work = Path.Combine(parent, "P2-" + Guid.NewGuid().ToString("N").Substring(0, 16));
            if (Directory.Exists(work)) throw new IOException("The temporary folder is already in use.");
            Directory.CreateDirectory(work);
            // Only remove files we created, and only before the patch script has started.
            var created = new List<string>();
            bool applying = false;
            try
            {
                var buffer = new byte[1024 * 1024];
                long total = 0, reported = 0;
                foreach (var item in current.Inventory.Files)
                {
                    cancel.ThrowIfCancellationRequested();
                    FileInfo original = item.Value;
                    string path = Path.Combine(work, item.Key);
                    Directory.CreateDirectory(Path.GetDirectoryName(path));
                    SourceFiles.CheckParents(Path.GetDirectoryName(path));
                    SourceFiles.Plain(original.FullName);
                    using (var input = original.OpenRead())
                    using (var output = new FileStream(path, FileMode.CreateNew, FileAccess.Write, FileShare.None))
                    {
                        created.Add(path);
                        int n;
                        while ((n = input.Read(buffer, 0, buffer.Length)) > 0)
                        {
                            cancel.ThrowIfCancellationRequested();
                            if (output.Position == 0 && item.Key.EndsWith(".mp4", IgnoreCase) &&
                                (n < 12 || buffer[4] != 'f' || buffer[5] != 't' || buffer[6] != 'y' || buffer[7] != 'p'))
                                throw new IOException("Invalid movie header in " + item.Key + ".");
                            output.Write(buffer, 0, n);
                            total += n;
                            if (total - reported >= 8 * 1024 * 1024)
                            {
                                progress?.Report(total);
                                reported = total;
                            }
                        }
                        if (output.Length != original.Length || File.GetLastWriteTimeUtc(original.FullName) != original.LastWriteTimeUtc)
                            throw new IOException("The original changed during copying. Check " + item.Key + ".");
                    }
                    File.SetLastWriteTimeUtc(path, original.LastWriteTimeUtc);
                }
                if (total != current.Inventory.Bytes) throw new IOException("The copy size changed.");
                cancel.ThrowIfCancellationRequested();
                // Each new install keeps its slots and controller profiles beside its own executable.
                string ini = Path.Combine(work, "p2_dark_en.ini");
                if (Game.Read(ini, "MAIN", "UAC_AWARE", "") != "0")
                {
                    Game.Write(ini, "MAIN", "UAC_AWARE", "0");
                    if (Game.Read(ini, "MAIN", "UAC_AWARE", "") != "0")
                        throw new IOException("Could not keep player files in the new folder.");
                }
                progress?.Report(total);
                cancel.ThrowIfCancellationRequested();
                applying = true;
                Package.Apply(work, false);
                CheckTarget(current, Destination);
                if (!Directory.Exists(Destination))
                    Directory.Move(work, Destination);
                else
                {
                    // Preserve the permissions of a pre-existing, empty destination. Never overwrite.
                    foreach (string path in Directory.GetFileSystemEntries(work)
                        .OrderBy(f => Path.GetFileName(f).Equals("P2Launcher.exe", IgnoreCase)))
                    {
                        string target = Path.Combine(Destination, Path.GetFileName(path));
                        if (Directory.Exists(path)) Directory.Move(path, target); else File.Move(path, target);
                    }
                    Directory.Delete(work);
                }
                return Path.Combine(Destination, "P2Launcher.exe");
            }
            catch (Exception ex)
            {
                if (!applying)
                {
                    try
                    {
                        foreach (string path in created)
                        {
                            SourceFiles.CheckParents(Path.GetDirectoryName(path));
                            File.Delete(path);
                        }
                        foreach (string dir in created.Select(p => Path.GetDirectoryName(p)).Distinct()
                            .OrderByDescending(p => p.Length))
                            for (string at = dir; at != work && Directory.Exists(at) && !Directory.EnumerateFileSystemEntries(at).Any();
                                at = Path.GetDirectoryName(at)) Directory.Delete(at);
                        Directory.Delete(work);
                    }
                    catch (Exception cleanup)
                    {
                        throw new IOException(ex.Message + " Partial copy at " + work + ". " + cleanup.Message, ex);
                    }
                    throw;
                }
                throw new IOException(ex.Message + " The original game is unchanged. Check the temporary copy at " + work +
                    " and the destination before retrying.", ex);
            }
        }
    }
}
