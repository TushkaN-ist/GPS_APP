#nullable enable
using System.Globalization;
using System.Text;
using System.Text.RegularExpressions;

// RLT1 overlays (and never edits) both versions of the M5 transport graph.
// All topology checks use TRN station numbers, not an unqualified place name.
sealed partial class Feed
{
    readonly record struct ClockWindow(int First, int Last);
    sealed record Platform(ushort Id, Stop Place);
    sealed record BoardTime(Platform Stop, int Arrival, int Departure);
    sealed record Train(string Key, uint Number, int Diameter, BoardTime[] Stops, uint Days);

    static int ClockMinute(string s)
    {
        if (s.Length == 0) return -1;
        var t = TimeOnly.ParseExact(s, "HH:mm", CultureInfo.InvariantCulture);
        return t.Hour * 60 + t.Minute;
    }

    // The operator may print two train numbers and a trailing slash.
    // The calendar link must identify the same origin, destination and run.
    static readonly Regex BoardRow = new(
        """<tr><td><a href="https://elektrichki\.net/raspisanie/([a-z0-9(),-]+~[a-z0-9(),-]+~\d{4})/">(\d{4}(?:/\d{4})?)/? [^<>]+</a></td><td>([\d:]*)</td><td>([\d:]*)</td><td>[^<>]*</td><td>(?:ежедневно|<a href=['"]https://elektrichki\.net/dni-sledovania/([^/'"]+)/['"]>особый[^<]*</a>)</td></tr>""",
        RegexOptions.CultureInvariant | RegexOptions.NonBacktracking);
    // Detect layout changes, including calendars that no longer match the
    // supported markup. Skipping a station could fabricate an express train.
    static readonly Regex BoardTrain = new(
        """https://elektrichki\.net/raspisanie/[^/"<>]+/">[67]\d{3}""",
        RegexOptions.CultureInvariant | RegexOptions.NonBacktracking);
    static MatchCollection BoardEntries(string page, string station)
    {
        var entries = BoardRow.Matches(page);
        int expected = BoardTrain.Count(page);
        if (expected == 0 || entries.Count(m => m.Groups[2].Value[0] is '6' or '7') != expected)
            throw new InvalidDataException("Incomplete station board " + station);
        return entries;
    }

    static int OsmStation(Stop stop) => int.Parse(stop.Code.AsSpan(3));

    static List<Train> LoadBoards(Link[] baseLines, string source, string stations, DateOnly start, string report)
    {
        var stops = baseLines.Where(l => l.Service.Kind == 2).SelectMany(l => l.Calls)
            .Select(c => c.Stop).Distinct().ToDictionary(OsmStation);
        // TRN1 numbers are assigned per export. Identify the second Bolshevo
        // platform by its branch instead of carrying an M5 station index.
        var fryazinoPlatforms = baseLines.Where(l => l.Service.Kind == 2 &&
                l.Calls.Any(c => c.Stop.Name == "Фрязино-Пассажирская"))
            .SelectMany(l => l.Calls).Select(c => c.Stop).Where(p => p.Name == "Болшево").Distinct().ToArray();
        var cycle = baseLines.Where(l => l.Service.Kind == 2 && (l.Flags & 1) != 0 &&
                        l.Service.Label is "D1" or "D2" or "D3" or "D4")
            .Select(l => (Id: l.Service.Label[1] - '0',
                          Stops: l.Calls.Where(c => (c.Flags & 4) == 0).Select(c => OsmStation(c.Stop)).ToArray())).ToList();
        var boardDir = Path.Combine(source,"boards");
        var calendars = Path.Combine(source,"calendars");
        var restrictions = TrainCancellations(Path.Combine(source, "rail-cancellations.tsv"), start);
        var tagged = new Dictionary<string, bool>(StringComparer.Ordinal);
        var rows = new Dictionary<(string Key, uint Number), List<BoardTime>>();
        var slugs = new HashSet<string>();
        var loaded = new HashSet<int>();
        foreach (var row in File.ReadLines(stations).Skip(1))
        {
            var f = row.Split('\t');
            if (f.Length != 3 || !Regex.IsMatch(f[0], @"^[a-z0-9(),-]+$") || !slugs.Add(f[0]) ||
                !ushort.TryParse(f[1], out ushort station) || !stops.TryGetValue(station, out var p) ||
                p.Name != f[2]) throw new InvalidDataException("Stale or ambiguous platform: " + row);
            string file = Path.Combine(boardDir, f[0] + ".html");
            if (!File.Exists(file)) throw new InvalidDataException("Missing station board " + f[0]);
            var platform = new Platform(station, p);
            foreach (Match m in BoardEntries(File.ReadAllText(file), f[0]))
            {
                var ids = m.Groups[2].Value.Split('/').Select(uint.Parse).ToArray();
                uint number = ids[0] | (ids.Length == 2 ? ids[1] << 16 : 0);
                if (ids[0] is < 6000 or > 7999) continue;
                int a = ClockMinute(m.Groups[3].Value), b = ClockMinute(m.Groups[4].Value);
                if (a < 0 && b < 0) continue;
                var key = (m.Groups[1].Value, number);
                bool special = m.Groups[5].Success;
                if (special && m.Groups[5].Value != key.Item1 ||
                    tagged.TryGetValue(key.Item1, out bool prior) && prior != special)
                    throw new InvalidDataException("Inconsistent train calendar " + key.Item1);
                tagged[key.Item1] = special;
                // Bol'shevo has different platforms half a kilometre apart.
                var at = platform;
                if (f[0]=="bolshevo" && key.Item1.Contains("fryazino-pass"))
                {
                    if (fryazinoPlatforms.Length != 1 || fryazinoPlatforms[0].Name != p.Name ||
                        Distance(fryazinoPlatforms[0], p) is < 200 or > 1000)
                        throw new InvalidDataException("Missing or ambiguous Bolshevo branch platform");
                    var branch = fryazinoPlatforms[0];
                    at = new Platform(checked((ushort)OsmStation(branch)), branch);
                }
                if (!rows.TryGetValue(key, out var calls)) rows.Add(key, calls = []);
                calls.Add(new(at, a, b));
                loaded.Add(at.Id);
            }
        }

        // All observed trips are shorter than half a day. Cut the circular
        // clock at its largest empty gap, retaining night trains after 24:00.
        var trains = new List<Train>();
        int shortRows = 0, rejected = 0, specialTrains = 0, cancelled = 0, inactive = 0;
        foreach (var pair in rows.OrderBy(r => r.Key.Key, StringComparer.Ordinal).ThenBy(r => r.Key.Number))
        {
            var stopsForTrip = pair.Value.Distinct().OrderBy(c => c.Arrival < 0 ? c.Departure : c.Arrival).ToArray();
            if (stopsForTrip.Length < 2) { shortRows++; continue; }
            if (stopsForTrip.Length > 255 || stopsForTrip.DistinctBy(c => c.Stop.Id).Count() != stopsForTrip.Length)
            { rejected++; continue; }
            static int Minute(BoardTime c) => c.Arrival < 0 ? c.Departure : c.Arrival;
            int n = stopsForTrip.Length, first = 0;
            for (int j = 1; j < n; j++)
                if (Minute(stopsForTrip[j]) - Minute(stopsForTrip[j-1]) > 720) first = j;
            var trip = new BoardTime[n];
            bool ok = true;
            for (int j = 0; j < n; j++)
            {
                var c = stopsForTrip[(j + first) % n];
                int add = j + first >= n ? 1440 : 0;
                int arr = Minute(c) + add;
                int dep = c.Departure < 0 ? arr : c.Departure + add;
                if (dep < arr) dep += 1440;
                if (dep - arr > 45 || dep >= 2880 || (j > 0 && c.Arrival < 0) || (j < n-1 && c.Departure < 0)) ok = false;
                if (j > 0)
                {
                    int d = Distance(trip[j-1].Stop.Place, c.Stop.Place);
                    int dt = arr - trip[j-1].Departure;
                    if (d is < 50 or > 85000 || dt < 0 || dt > 100 || d * 60 > 170000 * (dt + 1)) ok = false;
                }
                trip[j] = new(c.Stop, arr, dep);
            }
            if (!ok || trip[^1].Arrival <= trip[0].Departure || trip[^1].Arrival - trip[0].Departure > 480)
            { rejected++; continue; }

            int diameter = 0;
            if ((pair.Key.Number & 65535) is >= 7200 and < 7600 && !pair.Key.Key.Contains("aeroport-"))
            {
                // Bicycle permission must be supported by this direction in OSM.
                foreach (var d in cycle)
                {
                    int pos = 0;
                    foreach (int id in d.Stops)
                        if (id == trip[pos].Stop.Id && ++pos == n) break;
                    if (pos == n) { diameter = d.Id; break; }
                }
            }
            string slug = pair.Key.Key;
            bool special = tagged[slug];
            // If all early calls are missing, the origin could be yesterday.
            // Avoid assigning a date to such an ambiguous partial night run.
            if (special && stopsForTrip[first].Arrival >= 0 && trip[0].Departure < 4*60)
            { rejected++; continue; }
            uint days = special ? TrainDays(calendars, slug, start) : AllTrainDays;
            if (restrictions.TryGetValue(slug, out uint exceptions))
            {
                cancelled += System.Numerics.BitOperations.PopCount(days & exceptions);
                days &= ~exceptions;
            }
            if (days == 0) { inactive++; continue; }
            if (special) specialTrains++;
            trains.Add(new(slug, pair.Key.Number, diameter, trip, days));
        }
        int count = trains.Sum(t => t.Stops.Length);
        Console.WriteLine($"station_boards={loaded.Count} train_keys={rows.Count} one_stop={shortRows} rejected={rejected} " +
                          $"trains={trains.Count} timed_calls={count} bike={trains.Count(t => t.Diameter != 0)}");
        Console.WriteLine($"special_keys={tagged.Count(t => t.Value)} special_trains={specialTrains} " +
                          $"inactive={inactive} cancelled_dates={cancelled} calendar_patterns={trains.Select(t => t.Days).Distinct().Count()}");
        if (count > 160000 || trains.Count > 12000 || trains.Count == 0)
            throw new InvalidDataException("Missing or excessive commuter data");
        using var log = new StreamWriter(report, false, new UTF8Encoding(false));
        log.WriteLine("key\tnumber\tdiameter\tstation\tname\tarrival_min\tdeparture_min");
        foreach (var t in trains)
            foreach (var c in t.Stops)
                log.WriteLine($"{t.Key}\t{t.Number & 65535}\t{t.Diameter}\t{c.Stop.Id}\t{c.Stop.Place.Name}\t{c.Arrival}\t{c.Departure}");
        return trains;
    }

    public static void BuildRail(string source, string network, string stationList, string date, string output,
                                 string? backupMetro = null)
    {
        var start = DateOnly.ParseExact(date, "yyyy-MM-dd");
        if (start.Year is < 2000 or > 2098) throw new InvalidDataException("Expected 2000–2098");
        Directory.CreateDirectory(output);
        string metro = Path.Combine(output, "metro.tsv"), mcc = Path.Combine(output, "circle.tsv");
        // A temporary outage of the metro site must not suppress valid
        // commuter calendars. Expired backups use the PSP's interval fallback.
        string metroDir = backupMetro ?? Path.Combine(source, "metro");
        string stamp = Path.Combine(metroDir, "snapshot.txt");
        DateOnly metroDate = backupMetro == null ? start :
            File.Exists(stamp) ? DateOnly.ParseExact(File.ReadAllText(stamp).Trim(), "yyyy-MM-dd") : DateOnly.MinValue;
        bool useMetro = start.DayNumber - metroDate.DayNumber is >= 0 and < 30;
        string metroStatus = useMetro ? $"Метро и МЦК · справочник от {metroDate:dd.MM.yyyy}" :
                                       "Метро и МЦК · приближённое время без справочника станций";
        Console.WriteLine(metroStatus);
        if (useMetro)
        {
            WriteMetro(metroDir, network, metro);
            WriteCircle(metroDir, network, mcc);
        }
        else
        {
            File.WriteAllText(metro, "");
            File.WriteAllText(mcc, "");
        }
        string a = Path.Combine(network, "transit.bin"), b = Path.Combine(network, "scheduled.bin");
        static Link[] Prefix(string path) => RailTable.Load(path).Lines.TakeWhile(l => l.Service.Kind <= 2).ToArray();
        var lines = Prefix(b);
        var plain = Prefix(a);
        if (lines.Length != plain.Length || lines.Length == 0 || lines.Where((l,i) =>
            l.Service != plain[i].Service || l.Flags != plain[i].Flags || !l.Calls.SequenceEqual(plain[i].Calls)).Any())
            throw new InvalidDataException("Basic and scheduled rail station IDs must agree");
        var trains = LoadBoards(lines, source, stationList, start, Path.Combine(output, "trains.tsv"));
        WriteTrainDays(Path.Combine(output,"train-days.tsv"), trains, start);
        var served = trains.SelectMany(t => t.Stops.Select(c => (int)c.Stop.Id)).ToHashSet();
        var table = new Dictionary<(uint Id,int Call,int Day), (string From,string To,ClockWindow Window)>();
        foreach (var file in new[] {metro, mcc})
            foreach (var row in File.ReadLines(file).Skip(1))
            {
                var f = row.Split('\t');
                var w = new ClockWindow(int.Parse(f[5]), int.Parse(f[6]));
                if (w.First == -1 && w.Last == -1) continue;
                if (w.First is < 0 or >= 86400 || w.Last <= w.First || w.Last >= 172800)
                    throw new InvalidDataException("Invalid rail window: " + row);
                table.Add((uint.Parse(f[0]), int.Parse(f[1]), int.Parse(f[4])), (f[2],f[3],w));
            }
        var offsets = new uint[lines.Length];
        var windows = new List<ClockWindow>();
        for (int i = 0; i < lines.Length; i++)
        {
            var l = lines[i];
            if (l.Service.Kind == 2 && l.Service.Label != "14")
            {
                // Never let an eight-minute estimate beat a known train over
                // the same corridor. Remote M5 rail services remain available.
                if (l.Calls.Count(c => served.Contains(OsmStation(c.Stop))) >= 2 ||
                    l.Service.Label.StartsWith('D')) offsets[i] = uint.MaxValue;
                continue;
            }
            if (l.Service.Id is 173532 or 173940) continue; // Samara
            offsets[i] = checked((uint)windows.Count + 1);
            for (int j = 0; j + 1 < l.Calls.Length; j++)
                for (int k = 0; k < 4; k++)
                {
                    if (table.Remove((l.Service.Id,j,k), out var w))
                    {
                        if (w.From != l.Calls[j].Stop.Name || w.To != l.Calls[j+1].Stop.Name)
                            throw new InvalidDataException("Changed station order " + l.Service.Id);
                        windows.Add(w.Window);
                    }
                    else windows.Add(default);
                }
        }
        if (table.Count != 0 || windows.Count == 0 || windows.Count > 64000)
            throw new InvalidDataException("Unexpected rail directions");
        using var fileBytes = new MemoryStream();
        using var writer = new BinaryWriter(fileBytes);
        writer.Write("RLT1"u8); writer.Write(2); writer.Write(Crc(File.ReadAllBytes(a))); writer.Write(Crc(File.ReadAllBytes(b)));
        writer.Write(int.Parse(start.ToString("yyyyMMdd"))); writer.Write(int.Parse(start.AddDays(29).ToString("yyyyMMdd")));
        writer.Write(offsets.Length); writer.Write(windows.Count); writer.Write(trains.Count);
        writer.Write(trains.Sum(t => t.Stops.Length)); writer.Write(0);
        foreach (var offset in offsets) writer.Write(offset);
        foreach (var w in windows) { writer.Write(w.First); writer.Write(w.Last); }
        foreach (var t in trains) writer.Write(t.Days);
        int at = 0;
        foreach (var t in trains)
        {
            writer.Write(at); writer.Write((ushort)t.Stops.Length); writer.Write((byte)2); writer.Write((byte)(t.Diameter != 0 ? 1 : 0));
            writer.Write(t.Number); writer.Write(t.Diameter);
            at += t.Stops.Length;
        }
        foreach (var t in trains)
            for (int i = 0; i < t.Stops.Length; i++)
            {
                var c = t.Stops[i];
                writer.Write(c.Stop.Id);
                writer.Write((ushort)(i == 0 ? 1 : i + 1 == t.Stops.Length ? 2 : 3));
                writer.Write(i + 1 == t.Stops.Length ? 0 : Distance(c.Stop.Place, t.Stops[i+1].Stop.Place));
                writer.Write((ushort)c.Arrival); writer.Write((ushort)c.Departure);
            }
        fileBytes.Position = 40;
        writer.Write(Crc(fileBytes.GetBuffer().AsSpan(44, (int)fileBytes.Length-44)));
        string dest = Path.Combine(output, "railtime.bin");
        File.WriteAllBytes(dest + ".tmp", fileBytes.ToArray());
        File.Move(dest + ".tmp", dest, true);
        RailUpdateZip(output, start, source, metroStatus);
        Console.WriteLine($"railtime.bin={fileBytes.Length} windows={windows.Count(w => w.First != 0)} replaced={offsets.Count(o => o == uint.MaxValue)}");
    }
}
