using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.RegularExpressions;

namespace GpsTools
{
    internal static class LanguageTemplate
    {
        private static readonly Regex Message =
            new Regex(@"^MSG\((\w+),\s*""([^""]+)"",\s*""([^""]+)""\)$");
        private static readonly Regex Format = new Regex(@"%[.0-9]*[sduXf]");
        private static readonly UTF8Encoding Utf8 = new UTF8Encoding(false, true);

        private static IEnumerable<string> Tokens(string text) =>
            Format.Matches(text).Cast<Match>().Select(m => m.Value);

        internal static void Generate(string root, string outputDirectory)
        {
            // Keep the order from the headers, UTF-8 without a BOM and LF endings.
            var result = new StringBuilder(
                "# GPS Vector PSP. Copy to languages/xx.ini and change NAME.\n" +
                "# Save as UTF-8. Keep keys, format codes and argument order intact.\n" +
                "# Missing or invalid messages use English. Keep each label short.\n" +
                "NAME=English\n");
            var keys = new HashSet<string>(StringComparer.Ordinal);
            foreach (string header in new[] { "lang_strings.h", "lang_gps.h" })
            {
                string path = Path.Combine(root, "src/psp/include", header);
                int number = 0;
                foreach (string line in File.ReadLines(path, Utf8))
                {
                    number++;
                    if (line.Length == 0 || line.StartsWith("/*", StringComparison.Ordinal)) continue;
                    Match match = Message.Match(line);
                    if (!match.Success)
                        throw new InvalidDataException($"{header}({number}): invalid MSG line");
                    string key = match.Groups[1].Value;
                    string ru = match.Groups[2].Value;
                    string en = match.Groups[3].Value;
                    if (!keys.Add(key))
                        throw new InvalidDataException($"{header}({number}): duplicate key {key}");
                    if (!Tokens(ru).SequenceEqual(Tokens(en)) ||
                        Format.Replace(ru, "").Contains("%") || Format.Replace(en, "").Contains("%"))
                        throw new InvalidDataException($"{header}({number}): check format arguments in {key}");
                    result.Append(key).Append('=').Append(en).Append('\n');
                }
            }

            Directory.CreateDirectory(outputDirectory);
            string file = Path.Combine(outputDirectory, "en.ini");
            File.WriteAllText(file, result.ToString(), Utf8);
            Console.WriteLine($"{keys.Count} messages -> {file}");
        }
    }
}
