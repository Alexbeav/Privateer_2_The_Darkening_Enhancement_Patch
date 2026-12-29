using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;

namespace P2Launcher
{
    /// <summary>The game folder and the patch's settings files. The rules follow configTools.cpp.</summary>
    public class Game
    {
        public readonly string Folder;
        public string Exe => Path.Combine(Folder, "DARK.EXE");
        public string Patch => Path.Combine(Folder, "p2den.dll");
        /// <summary>Settings for the whole installation.</summary>
        public string MainIni => Path.Combine(Folder, "p2_dark_en.ini");
        /// <summary>Settings the game itself changes, one set per Windows user where the patch keeps them apart.</summary>
        public string UserIni => Path.Combine(DataFolder, "p2_dark_en_ingame.ini");
        public string ModsFolder => Path.Combine(Folder, "mods");
        public string ModsIni => Path.Combine(DataFolder, "mods", "mods.ini");
        public bool IsFound => File.Exists(Exe);
        public bool HasPatch => File.Exists(Patch);

        /// <summary>The installed patch, as ModList.VersionNumber gives it. 0 if there is none.</summary>
        public long PatchVersion
        {
            get
            {
                if (!HasPatch)
                    return 0;
                FileVersionInfo v = FileVersionInfo.GetVersionInfo(Patch);
                return ((v.FileMajorPart * 1000L + v.FileMinorPart) * 1000 + v.FileBuildPart) * 1000 + v.FilePrivatePart;
            }
        }

        public Game(string folder) { Folder = folder.TrimEnd('\\'); }

        public string DataFolder
        {
            get
            {
                int aware = int.TryParse(Read(MainIni, "MAIN", "UAC_AWARE", "1"), out int value) ? value : 1;
                string programs = Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86);
                bool isInPrograms = programs != "" && Folder.IndexOf(programs, StringComparison.Ordinal) >= 0;
                if (aware == 2 || (aware == 1 && isInPrograms))
                    return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "p2_dark_en");
                return Folder;
            }
        }

        [DllImport("kernel32", CharSet = CharSet.Unicode, SetLastError = true)]
        static extern int GetPrivateProfileString(string section, string key, string otherwise, StringBuilder result, int size, string file);
        [DllImport("kernel32", CharSet = CharSet.Unicode, SetLastError = true)]
        static extern bool WritePrivateProfileString(string section, string key, string value, string file);

        public static string Read(string file, string section, string key, string otherwise)
        {
            var text = new StringBuilder(1024);
            GetPrivateProfileString(section, key, otherwise, text, text.Capacity, file);
            return text.ToString();
        }

        /// <summary>Changes one line and keeps everything else, including comments.</summary>
        public static void Write(string file, string section, string key, string value)
        {
            if (!WritePrivateProfileString(section, key, value, file))
                throw new Win32Exception(Marshal.GetLastWin32Error());
        }

        // A drawing size and a graphics preset each have several settings that belong together.
        // Stage a copy beside the original so an unsuccessful edit cannot leave half a selection.
        internal void WriteSpace(params (string Key, string Value)[] changes)
        {
            string next = MainIni + "." + Guid.NewGuid().ToString("N") + ".tmp";
            byte[] original = File.ReadAllBytes(MainIni);
            var file = new FileStream(next, FileMode.CreateNew, FileAccess.Write, FileShare.None);
            try
            {
                using (file)
                    file.Write(original, 0, original.Length);
                foreach (var change in changes)
                    Write(next, "SPACE", change.Key, change.Value);
                if (changes.Any(c => Read(next, "SPACE", c.Key, "") != c.Value))
                    throw new IOException("The new graphics settings could not be saved.");
                if (!File.ReadAllBytes(MainIni).SequenceEqual(original))
                    throw new IOException("The settings changed during the edit. Open Video again and try once more.");
                File.Replace(next, MainIni, null, true);
            }
            finally { File.Delete(next); }
        }

        internal void EnableEnhancedGraphics() => WriteSpace(("WIDE", "1"), ("NEW_3D", "1"), ("SMOOTH", "1"), ("SMOOTH_TO_SCREEN", "0"));

        internal string MissingRuntime() => string.Join(", ", new[] { "WAIL32.dll", "MSS32.dll", "libvlc.dll", "libvlccore.dll" }
            .Where(name => !File.Exists(Path.Combine(Folder, name))));

        /// <summary>Has the patch write its settings file with the defaults, if there is none yet.</summary>
        public void Prepare()
        {
            if (!IsFound || !HasPatch || File.Exists(MainIni) || MissingRuntime() != "")
                return;
            using (Process process = Start("/build_config"))
                process.WaitForExit(15000);
        }

        public bool HasControls() => HasOption("/controls");

        /// <summary>True if this patch knows an option for its start. An older one would just start the game.</summary>
        public bool HasOption(string option)
        {
            if (!HasPatch)
                return false;
            byte[] data = File.ReadAllBytes(Patch), text = Encoding.Unicode.GetBytes(option + "\0");
            for (int i = 0; i + text.Length <= data.Length; i += 2)
            {
                int k = 0;
                while (k < text.Length && data[i + k] == text[k])
                    k++;
                if (k == text.Length)
                    return true;
            }
            return false;
        }

        /// <summary>True while the game runs, from whichever folder.</summary>
        public bool IsRunning()
        {
            Process[] all = Process.GetProcessesByName("DARK");
            foreach (Process one in all)
                one.Dispose();
            return all.Length > 0;
        }

        delegate bool WindowCallback(IntPtr window, IntPtr value);
        [DllImport("user32")]
        static extern bool EnumWindows(WindowCallback callback, IntPtr value);
        [DllImport("user32")]
        static extern bool IsWindowVisible(IntPtr window);
        [DllImport("user32")]
        static extern uint GetWindowThreadProcessId(IntPtr window, out uint process);

        /// <summary>True once a program shows a window, dialogs included.</summary>
        public static bool HasWindow(Process process)
        {
            uint wanted = (uint)process.Id;
            bool isFound = false;
            EnumWindows((window, value) =>
            {
                GetWindowThreadProcessId(window, out uint owner);
                isFound |= owner == wanted && IsWindowVisible(window);
                return !isFound;
            }, IntPtr.Zero);
            return isFound;
        }

        /// <summary>Not while a saved game is put into a slot, by this launcher or another one.</summary>
        public Process Start(string arguments = "") => StartChecked(arguments, null);

        internal void StartThrough(Action request) => StartChecked("", request);

        Process StartChecked(string arguments, Action request)
        {
            using (Turn turn = Turn.Take(3000))
            {
                if (turn == null)
                    throw new IOException("The saved games are being changed just now. Try again in a moment.");
                if (arguments == "" || arguments == "/recovery")
                {
                    string problem = new SaveList(this).StartupProblem();
                    if (problem != "")
                        throw new IOException(problem);
                }
                if (request != null)
                {
                    request();
                    return null;
                }
                return Process.Start(new ProcessStartInfo(Exe, arguments) { WorkingDirectory = Folder, UseShellExecute = false });
            }
        }
    }
}
