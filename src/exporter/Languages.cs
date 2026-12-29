using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.RegularExpressions;

namespace Exporter
{
    internal static class Languages
    {
        private static readonly UTF8Encoding Utf8 = new UTF8Encoding(false, true);
        private static readonly Regex Token = new Regex(@"\{([0-9])\}");
        private static readonly Dictionary<string, string> Russian = BuiltIn("ru"), English = BuiltIn("en");
        private static readonly Dictionary<string, Dictionary<string, string>> packs =
            new Dictionary<string, Dictionary<string, string>>(StringComparer.OrdinalIgnoreCase);
        private static string preference;
        public static string Current { get; private set; } = "ru";
        public static IEnumerable<string> Codes => packs.Keys;
        public static string Label(string code) => packs[code]["NAME"];

        private static Dictionary<string, string> Read(Stream stream)
        {
            var entries = new Dictionary<string, string>();
            using (var input = new StreamReader(stream, Utf8, false))
            {
                string line;
                while ((line = input.ReadLine()) != null)
                {
                    line = line.TrimStart('\ufeff').Trim();
                    int split = line.IndexOf('=');
                    if (split < 1 || line[0] == '#' || line[0] == ';') continue;
                    string value = line.Substring(split + 1).Trim();
                    if (value.Length > 0 && value.Length <= 1024 && !value.Any(char.IsControl))
                        entries[line.Substring(0, split).Trim()] = value;
                }
            }
            return entries;
        }

        private static Dictionary<string, string> BuiltIn(string code) =>
            Read(typeof(Languages).Assembly.GetManifestResourceStream("Exporter." + code + ".ini"));

        private static IEnumerable<string> Tokens(string value) =>
            Token.Matches(value).Cast<Match>().Select(m => m.Value).OrderBy(t => t);

        // A missing language pack or unreadable preferences cannot prevent startup.
        public static void Initialize(string home, string settingsFile)
        {
            preference = settingsFile;
            packs.Clear();
            packs.Add("ru", Russian);
            packs.Add("en", English);
            string directory = Path.Combine(home, "languages");
            try
            {
                if (Directory.Exists(directory))
                    foreach (string file in Directory.GetFiles(directory, "*.ini").OrderBy(p => p))
                        LoadFile(file);
            }
            catch (IOException) { }
            catch (UnauthorizedAccessException) { }
            Current = "ru";
            try
            {
                if (File.Exists(preference) && new FileInfo(preference).Length < 128)
                {
                    string code = File.ReadAllText(preference, Encoding.UTF8).Trim().ToLowerInvariant();
                    if (packs.ContainsKey(code)) Current = code;
                }
            }
            catch (IOException) { }
            catch (UnauthorizedAccessException) { }
        }

        private static void LoadFile(string file)
        {
            string code = Path.GetFileNameWithoutExtension(file).ToLowerInvariant();
            if (!Regex.IsMatch(code, @"^[a-z0-9_-]{1,32}$") || packs.ContainsKey(code)) return;
            try
            {
                if (new FileInfo(file).Length > 256 * 1024) return;
                var data = Read(File.OpenRead(file));
                if (!data.TryGetValue("NAME", out string name) || name.Length > 48 || Token.IsMatch(name)) return;
                if (data.TryGetValue("DEFAULT_FOLDER", out string folder) &&
                    (folder.Length > 80 || folder == "." || folder == ".." || folder.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0))
                    data.Remove("DEFAULT_FOLDER");
                var merged = new Dictionary<string, string>(English);
                foreach (var pair in data)
                    if (English.TryGetValue(pair.Key, out string original) && Tokens(original).SequenceEqual(Tokens(pair.Value)))
                        merged[pair.Key] = pair.Value;
                packs.Add(code, merged);
            }
            catch (DecoderFallbackException) { }
            catch (IOException) { }
            catch (UnauthorizedAccessException) { }
        }

        public static void Use(string code)
        {
            if (!packs.ContainsKey(code)) return;
            Current = code;
            try
            {
                Directory.CreateDirectory(Path.GetDirectoryName(preference));
                File.WriteAllText(preference, code, Utf8);
            }
            catch (IOException) { }
            catch (UnauthorizedAccessException) { }
        }

        public static string T(string key) => packs[Current][key];

        // Only numbered tokens are substituted, never a user-supplied format string.
        public static string F(string key, params string[] args) =>
            Token.Replace(T(key), m => args[m.Groups[1].Value[0] - '0']);

        // Existing workers send Russian descriptions after PROGRESS/ERROR.
        // Match only the bundled templates. File names, details from native
        // tools and the RESULT installation path are left untouched.
        private static readonly Dictionary<string, string> descriptions = new Dictionary<string, string>();
        private static readonly Dictionary<string, Regex> patterns = new Dictionary<string, Regex>();
        static Languages()
        {
            foreach (var pair in Russian)
            {
                if (!pair.Key.StartsWith("P_") && !pair.Key.StartsWith("E_")) continue;
                if (!Token.IsMatch(pair.Value)) descriptions[pair.Value] = pair.Key;
                else if (pair.Key != "P_METRES")
                {
                    var parts = Regex.Split(pair.Value, @"\{[0-9]\}").Select(Regex.Escape);
                    patterns[pair.Key] = new Regex("^" + string.Join("(.+?)", parts) + "$");
                }
            }
        }

        public static string Worker(string source)
        {
            if (Current == "ru" || string.IsNullOrEmpty(source) || source.Length > 2048) return source;
            if (descriptions.TryGetValue(source, out string key)) return T(key);
            foreach (var pair in patterns)
            {
                var match = pair.Value.Match(source);
                if (!match.Success) continue;
                string[] args = match.Groups.Cast<Group>().Skip(1).Select(c => c.Value).ToArray();
                if (pair.Key == "P_PART") args[1] = Worker(args[1]);
                if (pair.Key == "P_NO_LINKS" || pair.Key == "P_FEW_LINKS")
                {
                    args[0] = Worker(args[0]);
                    args[1] = Worker(args[1]);
                }
                if (pair.Key == "P_DEMO")
                    args[0] = string.Join(" / ", args[0].Split('/').Select(s => s.Trim()).Select(s =>
                        s.EndsWith(" м", StringComparison.Ordinal) ? F("P_METRES", s.Substring(0, s.Length - 2)) : Worker(s)));
                if (pair.Key == "E_READ")
                {
                    if (descriptions.TryGetValue(args[1], out string detail)) args[1] = T(detail);
                    else
                    {
                        var feature = patterns["E_PBF_FEATURE"].Match(args[1]);
                        if (feature.Success) args[1] = F("E_PBF_FEATURE", feature.Groups[1].Value);
                    }
                }
                return F(pair.Key, args);
            }
            return source;
        }

        public static string LogLine(string line)
        {
            foreach (string token in new[] { "ERROR ", "CANCELLED " })
                if (line.StartsWith(token, StringComparison.Ordinal))
                    return token + Worker(line.Substring(token.Length));
            return line.StartsWith("RESULT ", StringComparison.Ordinal) ? line : Worker(line);
        }
    }
}
