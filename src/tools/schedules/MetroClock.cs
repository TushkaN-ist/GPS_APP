#nullable enable
using System.Globalization;
using System.Text;
using System.Text.Json;

sealed partial class Feed
{
    // The operator's internal line IDs differ from the numbers on the map.
    // Line 4 branches share an ID. The next station determines the direction.
    static int MetroLineId(string label) => label.Trim().ToUpperInvariant() switch
    {
        "1" => 1, "2" => 2, "3" => 3, "4" or "4А" or "4A" => 4,
        "5" => 6, "6" => 5, "7" => 8, "8" => 9, "8А" or "8A" => 13,
        "9" => 7, "10" => 10, "11" => 11, "12" => 12,
        "15" => 17, "16" => 75, "17" => 83, _ => 0
    };

    static string MetroName(string name) =>
        new(name.ToLowerInvariant().Replace('ё', 'е').Replace("им. ", "имени ")
            .Where(char.IsLetterOrDigit).ToArray());

    static JsonDocument MetroData(string source)
    {
        // A saved copy of https://mosmetro.ru/passengers/information/stations
        // includes all lines in one Next.js response, with no station-level requests.
        if (Directory.Exists(source)) source = Path.Combine(source, "stations.html");
        string page = File.ReadAllText(source);
        int marker = page.IndexOf("id=\"__NEXT_DATA__\"", StringComparison.Ordinal);
        int start = marker < 0 ? -1 : page.IndexOf('>', marker);
        int end = start < 0 ? -1 : page.IndexOf("</script>", start, StringComparison.Ordinal);
        if (end <= start) throw new InvalidDataException("Expected the Mosmetro stations page");
        return JsonDocument.Parse(page.AsMemory(start + 1, end - start - 1));
    }

    static int MetroSeconds(string? value, bool last)
    {
        if (string.IsNullOrWhiteSpace(value)) return -1;
        // Some last trains only run as far as the named station on line 5.
        // These windows are valid for one adjacent pair, never a full circuit.
        // The MCC entry Хорошёво → Зорге uses "00,58" on weekends.
        string time = value.Trim().Split(" до ", 2)[0].Replace('.', ':').Replace(',', ':');
        if (!TimeOnly.TryParseExact(time, "HH:mm", CultureInfo.InvariantCulture, DateTimeStyles.None, out var clock))
            throw new InvalidDataException($"Invalid Mosmetro time '{value}'");
        int hours = clock.Hour + (last && clock.Hour < 5 ? 24 : 0);
        return (hours * 60 + clock.Minute) * 60;
    }

    public static void WriteMetro(string sourceDir, string networkDir, string outputTsv) =>
        WriteMosmetro(sourceDir, networkDir, outputTsv, circle: false);

    public static void WriteCircle(string sourceDir, string networkDir, string outputTsv) =>
        WriteMosmetro(sourceDir, networkDir, outputTsv, circle: true);

    static void WriteMosmetro(string sourceDir, string networkDir, string outputTsv, bool circle)
    {
        // The MCC is rail in TRN1 (both OSM directions), line 16 in Mosmetro.
        // Station pairs determine direction even when the start of the ring differs.
        int LineId(Link link)
        {
            if (circle) return link.Service is { Kind: 2, Id: 6548266 or 6548267 } ? 16 : 0;
            return link.Service.Kind == 1 ? MetroLineId(link.Service.Label) : 0;
        }
        using var data = MetroData(sourceDir);
        var queries = data.RootElement.GetProperty("props").GetProperty("pageProps")
            .GetProperty("dehydratedState").GetProperty("queries");
        var stations = queries.EnumerateArray().Single(q => q.GetProperty("queryKey")[0].GetString() == "stations")
            .GetProperty("state").GetProperty("data");
        var ids = new Dictionary<(int Line, string Name), int>();
        var windows = new Dictionary<(int From, int To, int Day), (int First, int Last)>();
        var links = RailTable.Load(Path.Combine(networkDir, "scheduled.bin")).Lines
            .Where(l => LineId(l) != 0).ToArray();
        var lines = links.Select(LineId).ToHashSet();
        foreach (var station in stations.EnumerateArray())
        {
            int line = station.GetProperty("lineId").GetInt32();
            if (!lines.Contains(line)) continue;
            int id = station.GetProperty("id").GetInt32();
            string name = station.GetProperty("name").GetProperty("ru").GetString()!;
            ids.Add((line, MetroName(name)), id);
            foreach (var direction in station.GetProperty("scheduleTrains").EnumerateObject())
            foreach (var row in direction.Value.EnumerateArray())
            {
                int to = row.GetProperty("stationToId").GetInt32();
                int day = row.GetProperty("dayType").GetString() switch
                {
                    "EVEN" => 0, "ODD" => 1, _ => throw new InvalidDataException("Unknown Mosmetro day type")
                };
                if (row.GetProperty("weekend").GetBoolean()) day += 2;
                int first = MetroSeconds(row.GetProperty("first").GetString(), false);
                int last = MetroSeconds(row.GetProperty("last").GetString(), true);
                if (last >= 0 && last <= first) throw new InvalidDataException($"Invalid Mosmetro window for {name}");
                windows.Add((id, to, day), (first, last));
            }
        }

        var tsv = new StringBuilder("osm_id\tcall\tfrom\tto\tday\tfirst\tlast\n");
        int total = 0, found = 0;
        foreach (var link in links)
        {
            int line = LineId(link);
            var stops = link.Calls.Select(c => ids.GetValueOrDefault((line, MetroName(c.Stop.Name)), -1)).ToArray();
            // Samara also has a line 1 and a station named Спортивная.
            if (!circle && stops.Count(id => id >= 0) < 2) continue;
            for (int i = 0; i + 1 < stops.Length; i++)
            for (int day = 0; day < 4; day++)
            {
                var (first, last) = windows.GetValueOrDefault((stops[i], stops[i + 1], day), (-1, -1));
                string from = link.Calls[i].Stop.Name, to = link.Calls[i + 1].Stop.Name;
                tsv.Append($"{link.Service.Id}\t{i}\t{from}\t{to}\t{day}\t{first}\t{last}\n");
                total++;
                if (first >= 0 && last >= 0) found++;
            }
        }
        if (found == 0) throw new InvalidDataException("No matching Mosmetro station pairs in scheduled.bin");
        File.WriteAllText(outputTsv, tsv.ToString(), new UTF8Encoding(false));
        string mode = circle ? "circle" : "metro";
        Console.WriteLine($"{mode}_windows={found} {mode}_missing={total - found} {mode}_total={total}");
    }
}
