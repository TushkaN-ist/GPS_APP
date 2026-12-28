using System.Text;
using System.Text.RegularExpressions;

namespace Maps;

// Collect translated addresses and street labels while geometry streams past.
// Overlapping extracts must not give border ways an extra vote.
internal sealed class OsmNames
{
    // Match the built-in glyph sets from src/tools/Art.cs.
    private const string Extra = "Ёё©°ĄąĆćĘęŁłŃńŒœŚśŸŹźŻżČčŠšŽžĞğİıŞşҐґЄєІіЇїЎўӘәҒғҚқҢңӨөҰұҮүҺһ¡¿«»·–—‘’“”„…№";
    internal static bool Supported(char c) => c is >= ' ' and <= '~' or >= 'А' and <= 'я'
        or >= '\u00c0' and <= '\u00ff' || Extra.Contains(c);
    private static readonly Regex Language = new(@"\A[a-zA-Z]{2,3}(?:[-_][a-zA-Z]{2,8}){0,2}\z");
    private static string Text(string value) =>
        string.Join(' ', value.Normalize(NormalizationForm.FormC).Split((char[])null, StringSplitOptions.RemoveEmptyEntries));

    private readonly HashSet<(char, long)> seen = new();
    private readonly Dictionary<(string Code, string Source), Dictionary<(bool Primary, string Value), int>> votes = new();

    internal void Add(char type, long id, Dictionary<string, string> tags)
    {
        if (!tags.ContainsKey("name") && !tags.ContainsKey("addr:street")) return;
        bool named = (type == 'w' && tags.ContainsKey("highway"))
            || (type == 'r' && tags.GetValueOrDefault("type") is "street" or "associatedStreet")
            || tags.GetValueOrDefault("place") is "city" or "town" or "village" or "hamlet"
                or "isolated_dwelling" or "allotments" or "suburb";
        if (!named && !tags.ContainsKey("addr:street")) return;
        bool accepted = false;
        foreach (var (key, raw) in tags)
        {
            bool primary = key.StartsWith("name:", StringComparison.Ordinal);
            if (primary ? !named : !key.StartsWith("addr:street:", StringComparison.Ordinal)) continue;
            string original = tags.GetValueOrDefault(primary ? "name" : "addr:street");
            if (string.IsNullOrEmpty(original)) continue;
            string code = key[(primary ? 5 : 12)..];
            if (code.Length > 16 || !Language.IsMatch(code)) continue;
            code = code.ToLowerInvariant().Replace('_', '-');
            if (code.Split('-')[0] is "alt" or "fix" or "int" or "loc" or "nat" or "old" or "ref" or "reg" or "src" or "sym")
                continue;
            string value = Text(raw);
            if (value.Length == 0 || value.Contains(';') || !value.All(Supported)) continue;
            string source = Text(original);
            if (source.Length == 0) continue;
            if (!accepted && !seen.Add((type, id))) return;
            accepted = true;
            if (!votes.TryGetValue((code, source), out var counts)) votes[(code, source)] = counts = new();
            counts[(primary, value)] = counts.GetValueOrDefault((primary, value)) + 1;
        }
    }

    internal Dictionary<string, Dictionary<string, string>> Result()
    {
        var result = new Dictionary<string, Dictionary<string, string>>();
        foreach (var ((code, source), choices) in votes)
        {
            // Prefer a named street over individual building tags, then frequency and spelling.
            var winner = choices.OrderByDescending(c => c.Key.Primary).ThenByDescending(c => c.Value)
                .ThenBy(c => c.Key.Value, StringComparer.Ordinal).First().Key.Value;
            if (!result.TryGetValue(code, out var names)) result[code] = names = new();
            names[source] = winner;
        }
        return result;
    }

    internal static Dictionary<string, Dictionary<string, string>> Extract(string[] files)
    {
        var names = new OsmNames();
        foreach (string file in files.Order(StringComparer.OrdinalIgnoreCase))
            Osm.Read(file, n => names.Add('n', n.Id, n.Tags), w => names.Add('w', w.Id, w.Tags),
                r => names.Add('r', r.Id, r.Tags), locations: false);
        return names.Result();
    }
}
