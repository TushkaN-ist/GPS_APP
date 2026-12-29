using static Exporter.Languages;
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text;
using System.Threading.Tasks;
using System.Web.Script.Serialization;

namespace Exporter
{
    internal sealed class Settings
    {
        public readonly List<string> Files = new List<string>();
        public double[] Center, Demo;
        public string Name = "", Output = "";
        public bool Container = true;
        public int VolumeMiB = 1900;
        public static bool ValidVolume(int mib) => mib >= 1 && mib <= 2047;

        public static string DefaultTitle(string file)
        {
            string s = Path.GetFileName(file);
            s = s.Substring(0, s.Length - 8);
            foreach (string suffix in new[] { "-latest", "-fed-district" })
                if (s.EndsWith(suffix, StringComparison.OrdinalIgnoreCase)) s = s.Substring(0, s.Length - suffix.Length);
            s = s.Replace('-', ' ').Replace('_', ' ').Trim();
            if (s.Length == 0) return s;
            s = char.ToUpperInvariant(s[0]) + s.Substring(1);
            while (Encoding.UTF8.GetByteCount(s) > 95) s = s.Substring(0, s.Length - 1);
            return s;
        }

        public static bool Coordinate(string s, bool latitude, out double value)
        {
            return double.TryParse(s.Trim().Replace(',', '.'), NumberStyles.AllowLeadingSign | NumberStyles.AllowDecimalPoint,
                CultureInfo.InvariantCulture, out value) && (latitude ? Math.Abs(value) < 90 : Math.Abs(value) <= 180);
        }

        public string Validate()
        {
            if (Files.Count == 0) return T("ADD_INPUT");
            if (string.IsNullOrWhiteSpace(Name)) return T("ENTER_NAME");
            if (Name.Trim().Any(char.IsControl) || Encoding.UTF8.GetByteCount(Name.Trim()) > 95)
                return T("SHORTEN_NAME");
            if (!ValidVolume(VolumeMiB)) return T("E_VOLUME");
            try
            {
                string p = Output.Trim();
                if (p.Length < 3 || (!p.StartsWith(@"\\") && (p[1] != ':' || (p[2] != '\\' && p[2] != '/'))) ||
                    p.IndexOfAny(Path.GetInvalidPathChars()) >= 0 || p.IndexOfAny(new[] { '*', '?' }) >= 0 || File.Exists(Path.GetFullPath(p)))
                    return T("FULL_PATH");
            }
            catch (Exception) { return T("CHECK_PATH"); }
            return null;
        }

        public string Json()
        {
            string error = Validate();
            if (error != null) throw new ArgumentException(error);
            foreach (var file in Files)
                if (!File.Exists(file) || !file.EndsWith(".osm.pbf", StringComparison.OrdinalIgnoreCase))
                    throw new FileNotFoundException(F("CHECK_INPUT", file));
            return new JavaScriptSerializer().Serialize(new
            {
                inputs = Files.Select(Path.GetFullPath).ToArray(),
                name = Name.Trim(),
                output = Path.GetFullPath(Output.Trim()),
                center = Center,
                demo = Demo,
                container = Container,
                volumeMiB = VolumeMiB
            });
        }
    }

    // One instance per export. stdout and stderr are drained concurrently, also when a dialog is open.
    internal sealed class Engine
    {
        public static readonly int[] Thresholds = { 0, 10, 55, 70, 95 };
        public static readonly string[] StageKeys = { "STAGE_BOUNDS", "STAGE_ROADS", "STAGE_ADDRESS", "STAGE_TILES", "STAGE_INSTALL" };
        public static readonly int[] PartThresholds = { 0, 3, 9, 83, 95 };
        public static readonly string[] PartKeys = { "STAGE_BOUNDS", "STAGE_SPLIT", "STAGE_PARTS", "STAGE_LINKS", "STAGE_INSTALL" };
        public int Parts { get; private set; }
        public int Connected { get; private set; }
        public string Result { get; private set; }
        public string Error { get; private set; }
        public int ExitCode { get; private set; } = -1;
        public bool Cancelled => ExitCode == 2 || forced;
        public bool Ok => ExitCode == 0 && Installed(Result);
        // RESULT identifies a map directory or the first volume of a set.
        internal static bool Installed(string path) => !string.IsNullOrEmpty(path) &&
            (Directory.Exists(path) || (path.EndsWith(".gpsmap", StringComparison.OrdinalIgnoreCase) && File.Exists(path)));
        private readonly string config = Path.Combine(Path.GetTempPath(), "PSPMap_" + Guid.NewGuid().ToString("N") + ".json");
        private readonly object gate = new object();
        private Process process;
        private bool done, forced;

        public static bool ProgressLine(string line, out int percent, out string detail)
        {
            percent = 0; detail = line;
            if (!line.StartsWith("PROGRESS ", StringComparison.Ordinal)) return false;
            int split = line.IndexOf(' ', 9);
            if (split < 0 || !int.TryParse(line.Substring(9, split - 9), NumberStyles.None, CultureInfo.InvariantCulture, out percent) || percent > 100) return false;
            detail = line.Substring(split + 1);
            return true;
        }

        public Task RunAsync(string directory, Settings settings, IProgress<string> progress)
        {
            string json = settings.Json();
            string exe = Path.Combine(directory, "engine", "map_export.exe");
            if (!File.Exists(exe)) throw new FileNotFoundException(T("MISSING_ENGINE"));
            return Task.Run(() =>
            {
                try
                {
                    File.WriteAllText(config, json, new UTF8Encoding(false));
                    var start = new ProcessStartInfo(exe, "--config \"" + config + "\"")
                    {
                        WorkingDirectory = directory,
                        UseShellExecute = false,
                        CreateNoWindow = true,
                        RedirectStandardOutput = true,
                        RedirectStandardError = true,
                        StandardOutputEncoding = Encoding.UTF8,
                        StandardErrorEncoding = Encoding.UTF8
                    };
                    using (var p = new Process { StartInfo = start })
                    {
                        p.OutputDataReceived += (_, e) =>
                        {
                            if (e.Data == null) return;
                            if (e.Data.StartsWith("RESULT ", StringComparison.Ordinal)) Result = e.Data.Substring(7);
                            if (e.Data.StartsWith("PARTS ", StringComparison.Ordinal))
                            {
                                var fields = e.Data.Split(' ');
                                if (fields.Length == 3 && int.TryParse(fields[1], out int parts) && int.TryParse(fields[2], out int modes))
                                { Parts = parts; Connected = modes; }
                            }
                            if (e.Data.StartsWith("ERROR ", StringComparison.Ordinal)) Error = e.Data.Substring(6);
                            progress.Report(e.Data);
                        };
                        p.ErrorDataReceived += (_, e) => { if (e.Data != null) progress.Report(e.Data); };
                        p.Start();
                        lock (gate) process = p;
                        p.BeginOutputReadLine();
                        p.BeginErrorReadLine();
                        p.WaitForExit();
                        lock (gate) process = null;
                        ExitCode = p.ExitCode;
                    }
                    if (!Cancelled && !Ok && string.IsNullOrEmpty(Error)) Error = T("BUILD_ERROR");
                }
                finally
                {
                    lock (gate) { done = true; process = null; }
                    foreach (string path in new[] { config, config + ".cancel" })
                        try { File.Delete(path); } catch (IOException) { } catch (UnauthorizedAccessException) { }
                }
            });
        }

        public async Task CancelAsync()
        {
            lock (gate)
            {
                if (done) return;
                File.WriteAllText(config + ".cancel", "");
            }
            // Let the converter remove its working directory before resorting to process-tree termination.
            await Task.Delay(TimeSpan.FromSeconds(15)).ConfigureAwait(false);
            lock (gate)
            {
                if (done || process == null || process.HasExited) return;
                var start = new ProcessStartInfo(Path.Combine(Environment.SystemDirectory, "taskkill.exe"),
                    "/PID " + process.Id + " /T /F")
                { UseShellExecute = false, CreateNoWindow = true };
                using (var kill = Process.Start(start))
                {
                    kill.WaitForExit();
                    forced = kill.ExitCode == 0;
                    if (!forced && !process.HasExited) throw new IOException(T("STOP_ERROR"));
                }
            }
        }
    }
}
