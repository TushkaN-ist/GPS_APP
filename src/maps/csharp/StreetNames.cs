using System.IO.Compression;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace Maps;

internal static class StreetNames
{
    private static readonly Regex BaseFont = new(@"[\uD800-\uDBFF][\uDC00-\uDFFF]|[^ -~А-Яа-яЁё]");
    private static readonly Regex Cyrillic = new("[А-Яа-яЁё]");

    internal static string Short(string name) =>
        name.Replace("улица ", "ул. ").Replace(" улица", " ул.").Replace("проспект", "пр-т")
            .Replace("набережная", "наб.").Replace("шоссе", "ш.").Replace("переулок", "пер.");

    internal static void Restore(Dictionary<string, string> restore, string name)
    {
        if (restore == null || !BaseFont.IsMatch(name) || !name.All(OsmNames.Supported)) return;
        string key = BaseFont.Replace(name, "-");
        // Ambiguous glyph sequences should retain their original compact spelling.
        if (!restore.TryAdd(key, name) && restore[key] != name) restore[key] = null;
    }

    private static Dictionary<string, string> Pairs(string code, Dictionary<string, string> translations)
    {
        var aliases = new Dictionary<string, string>();
        var originals = new Dictionary<string, string>();
        foreach (var (original, value) in translations.OrderBy(t => t.Key, StringComparer.Ordinal))
        {
            if (original == value && ((code == "ru" && Cyrillic.IsMatch(original))
                                      || (code == "en" && !Cyrillic.IsMatch(original)))) continue;
            originals[Addresses.Clean(original)] = value;
            foreach (string label in new[] { original, Short(original) })
            {
                aliases.TryAdd(BaseFont.Replace(label, "-"), value);
                aliases.TryAdd(label, value);
            }
        }
        foreach (var (key, value) in originals) aliases[key] = value;
        return aliases;
    }

    // NAM1: independently compressed language sections. Each section starts with a
    // table of offsets into its UTF-8 pool. PSP uses strcmp on keys for binary search.
    internal static void Pack(string path, Dictionary<string, Dictionary<string, string>> names,
        Dictionary<string, string> restore = null)
    {
        var sections = names.Keys.Order(StringComparer.Ordinal).ToList();
        var common = restore?.Where(p => p.Value != null).ToDictionary();
        if (common?.Count > 0) sections.Insert(0, "*");
        if (sections.Count > 2048) throw new InvalidDataException("Too many NAM1 languages");
        using var output = new BinaryWriter(File.Create(path));
        var file = output.BaseStream;
        output.Write("NAM1"u8);
        output.Write(0);
        output.Write(new byte[32 * sections.Count]);
        int count = 0;
        foreach (string code in sections)
        {
            var pairs = code == "*" ? common : Pairs(code, names[code]);
            if (pairs.Count == 0) continue;
            if (code.Length is < 1 or > 16 || code.Any(c => !char.IsAsciiLetterOrDigit(c) && c is not '-' and not '_' and not '*'))
                throw new InvalidDataException($"Invalid NAM1 language {code}");
            var entries = pairs.Select(p => (Key: Encoding.UTF8.GetBytes(p.Key), Value: Encoding.UTF8.GetBytes(p.Value))).ToArray();
            Array.Sort(entries, (a, b) => a.Key.AsSpan().SequenceCompareTo(b.Key));
            int start = checked((int)file.Position), pool = 0;
            using (var zip = new ZLibStream(file, CompressionLevel.SmallestSize, leaveOpen: true))
            using (var section = new BinaryWriter(zip))
            {
                foreach (var entry in entries)
                {
                    if (entry.Key.Length == 0 || entry.Value.Length == 0 || entry.Key.Contains((byte)0) || entry.Value.Contains((byte)0))
                        throw new InvalidDataException("Empty or invalid NAM1 entry");
                    section.Write(pool);
                    pool = checked(pool + entry.Key.Length + entry.Value.Length + 2);
                }
                foreach (var entry in entries)
                {
                    section.Write(entry.Key);
                    section.Write((byte)0);
                    section.Write(entry.Value);
                    section.Write((byte)0);
                }
            }
            int end = checked((int)file.Position);
            file.Position = 8 + 32 * count++;
            output.Write(Encoding.ASCII.GetBytes(code.PadRight(16, '\0')));
            output.Write(start);
            output.Write(end - start);
            output.Write(checked(4 * pairs.Count + pool));
            output.Write(pairs.Count);
            file.Position = end;
        }
        file.Position = 4;
        output.Write(count);
    }

    private static Dictionary<string, Dictionary<string, string>> Cache(string path)
    {
        using var json = JsonDocument.Parse(File.ReadAllText(path));
        return json.RootElement.EnumerateObject().ToDictionary(p => p.Name,
            p => p.Value.EnumerateObject().ToDictionary(e => e.Name, e => e.Value.GetString()));
    }

    internal static void Run(string[] args)
    {
        var files = new List<string>();
        string output = null, cache = null;
        bool restore = false;
        for (int i = 0; i < args.Length; i++)
            switch (args[i])
            {
                case "--restore" when !restore: restore = true; break;
                case "--out" when i + 1 < args.Length: output = args[++i]; break;
                case "--cache" when i + 1 < args.Length: cache = args[++i]; break;
                default:
                    if (args[i].StartsWith('-')) throw new ArgumentException("Invalid argument " + args[i]);
                    files.Add(args[i]);
                    break;
            }
        if (output == null || (files.Count == 0) == (cache == null) || (restore && cache != null))
            throw new ArgumentException("street_names --out FILE ([--restore] PBF... | --cache FILE)");
        if (files.Append(cache).Any(p => p != null && string.Equals(Path.GetFullPath(p),
            Path.GetFullPath(output), StringComparison.OrdinalIgnoreCase)))
            throw new ArgumentException("Choose a separate output file for the NAM1 dictionary");
        // The CLI can update a live installation. Keep its old dictionary if a
        // malformed language cache or a full memory stick aborts the write.
        string temp = output + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try
        {
            if (restore) RegionTiles.Build(files.ToArray(),null,temp,null);
            else Pack(temp, cache == null ? OsmNames.Extract(files.ToArray()) : Cache(cache));
            File.Move(temp, output, true);
        }
        finally { File.Delete(temp); }
        Console.WriteLine($"{output} {new FileInfo(output).Length} bytes");
    }
}
