using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Security.Cryptography;
using System.Text;
using System.Threading.Tasks;

namespace P2Setup
{
    // One release per installer. Verify the complete, separately distributed ZIP
    // before extracting it. Its Setup.ps1 owns all changes to the chosen game.
    public static class Package
    {
        // Build.ps1 -Pin writes the digest of the release here.
        public const string Expected = "0000000000000000000000000000000000000000000000000000000000000000";
        public static string Version => typeof(Package).Assembly.GetName().Version.ToString();
        public static string Backup => "before-" + Version;
        internal static string Sha(Stream stream)
        {
            using (var h = SHA256.Create())
                return BitConverter.ToString(h.ComputeHash(stream)).Replace("-", "").ToLowerInvariant();
        }

        internal static readonly Lazy<string[]> FileNames = new Lazy<string[]>(() =>
        {
            using (var stream = typeof(Package).Assembly.GetManifestResourceStream("Privateer2.Release.zip"))
            using (var zip = new ZipArchive(stream, ZipArchiveMode.Read))
                return zip.Entries.Select(e => e.FullName).ToArray();
        });

        internal static readonly Lazy<long[]> FileSizes = new Lazy<long[]>(() =>
        {
            using (var stream = typeof(Package).Assembly.GetManifestResourceStream("Privateer2.Release.zip"))
            using (var zip = new ZipArchive(stream, ZipArchiveMode.Read))
                return zip.Entries.Select(e => e.Length).ToArray();
        });

        internal static string Apply(string directory, bool restore, bool integrated = false)
        {
            Copy actual = Discovery.Check(directory);
            if (!string.Equals(actual.Folder, directory, StringComparison.OrdinalIgnoreCase) ||
                !(restore ? actual.CanRestore : actual.CanInstall))
                throw new InvalidOperationException("The selected installation has changed. Check it again. " + actual.Message);
            if (integrated && actual.Registration == null)
                throw new InvalidOperationException("The selected game is no longer registered with the store.");
            string staging = Path.Combine(Path.GetTempPath(), "Privateer2-" + Guid.NewGuid().ToString("N"));
            var created = new List<string>();
            string output;
            using (var payload = typeof(Package).Assembly.GetManifestResourceStream("Privateer2.Release.zip"))
            {
                if (payload == null || Sha(payload) != Expected)
                    throw new InvalidDataException("This installer is damaged. Download a fresh copy.");
                payload.Position = 0;
                if (Directory.Exists(staging)) throw new IOException("Please try again with a new temporary folder.");
                Directory.CreateDirectory(staging);
                try
                {
                    using (var zip = new ZipArchive(payload, ZipArchiveMode.Read))
                    {
                        foreach (var entry in zip.Entries)
                        {
                            if (entry.Name != entry.FullName || entry.Name == "" || entry.Name.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0)
                                throw new InvalidDataException("Unexpected file in this release.");
                            string path = Path.Combine(staging, entry.Name);
                            using (var f = new FileStream(path, FileMode.CreateNew, FileAccess.Write, FileShare.None))
                            using (var src = entry.Open())
                            {
                                created.Add(path);
                                src.CopyTo(f);
                            }
                        }
                    }
                    string script = Path.Combine(staging, "Setup.ps1");
                    var start = new ProcessStartInfo {
                        FileName = Path.Combine(Environment.SystemDirectory, @"WindowsPowerShell\v1.0\powershell.exe"),
                        Arguments = "-NoLogo -NoProfile -NonInteractive -File \"" + script + "\" -Game \"" + directory + "\"" + (restore ? " -Rollback" : ""),
                        WorkingDirectory = staging, UseShellExecute = false, CreateNoWindow = true,
                        RedirectStandardOutput = true, RedirectStandardError = true,
                        StandardOutputEncoding = Encoding.GetEncoding(CultureInfo.CurrentCulture.TextInfo.OEMCodePage),
                        StandardErrorEncoding = Encoding.GetEncoding(CultureInfo.CurrentCulture.TextInfo.OEMCodePage)
                    };
                    // On a fresh copy all settings are local. Never import an unrelated roaming profile.
                    if (!restore && !integrated) start.EnvironmentVariables["APPDATA"] = staging;
                    using (var process = Process.Start(start))
                    {
                        Task<string> text = process.StandardOutput.ReadToEndAsync();
                        Task<string> errors = process.StandardError.ReadToEndAsync();
                        process.WaitForExit();
                        output = (text.Result + Environment.NewLine + errors.Result).Trim();
                        if (process.ExitCode != 0)
                            throw new InvalidOperationException(output.Length == 0 ? "Setup stopped. Check the game folder and backup." : output);
                        string confirmation = restore ? "The files from before build " + Version + " are back, and every file was checked." :
                            "Build " + Version + " is installed, and every file was checked.";
                        if (!output.Contains(confirmation))
                            throw new InvalidOperationException("Setup did not confirm the result. Check the backup and game files. " + output);
                    }
                }
                finally
                {
                    // Delete only the temporary files created above. Never recurse into another directory.
                    foreach (string f in created)
                        try { File.Delete(f); } catch (IOException) { } catch (UnauthorizedAccessException) { }
                    try { Directory.Delete(staging); } catch (IOException) { } catch (UnauthorizedAccessException) { }
                }
            }
            return output;
        }
    }
}
