using P2Launcher;
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Security;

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
        internal Storefront Registration { get; set; }
        internal SourceFiles Inventory { get; set; }
        public long CopyBytes => Inventory?.Bytes ?? 0;
        public int Movies => Inventory?.MovieCount ?? 0;
        public string Heading => Store + (string.IsNullOrEmpty(Version) ? "" : "    ·    " + Version);
        public string Badge => CanRestore ? "Backup found" : CanInstall ? "Compatible" : "Check files";
    }

    public static class Discovery
    {
        const string ExeHash = "8ea24cf9b6a78d377f9c0300aa077b75f49298dc0d57895c042e149dff3b7b08";
        const string DosHash = "3049cbc29ff5edc4171ad9bd45d93e5849b3951c3e0646cfc999171a0facf386";
        static bool Unavailable(Exception e) => e is IOException || e is UnauthorizedAccessException ||
            e is SecurityException || e is System.ComponentModel.Win32Exception || e is ArgumentException || e is NotSupportedException;

        internal static string Local(string raw) => Storefront.Local(raw);

        internal static bool Library(string file)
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
                c.Inventory = new SourceFiles(folder);
                c.Registration = Storefront.At(folder);
                if (c.Registration != null) c.Store = c.Registration.Store;
                c.CanInstall = true;
                c.Message = "Checked game data, media libraries, " + c.Movies + " movie files and all ten slots.";
            }
            catch (Exception ex) when (Unavailable(ex))
            {
                c.CanInstall = false;
                c.Message = "Could not read the installation. " + ex.Message;
            }
            return c;
        }

        static List<Copy> Inspect(IEnumerable<Storefront> entries) =>
            entries.Select(s => Check(s.Folder, s.Store)).ToList();

        public static List<Copy> Find(IEnumerable<string> steamRoots, IEnumerable<string> gogRoots, IEnumerable<string> steamGames) =>
            Inspect(Storefront.Find(steamRoots, gogRoots, steamGames));

        public static List<Copy> Scan() => Inspect(Storefront.Installed());
    }
}
