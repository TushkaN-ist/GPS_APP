#nullable enable
using System.Globalization;

// Convert the Moscow open-data tables into directed TRN1 patterns and SCH1 calendars.
// Station identity comes from the operator, including opposite platforms with identical names.
sealed partial class Feed
{
    readonly record struct Calendar(int First, int Last, int Mask);
    sealed record Stop(int X, int Y, string Name, string Code);
    sealed record Service(uint Id, string Label, byte Kind);
    readonly record struct Visit(int Order, int Minute, Stop Stop);
    sealed class Run(Service service, Calendar calendar)
    {
        public readonly Service Service = service;
        public readonly Calendar Calendar = calendar;
        public readonly List<Visit> Visits = [];
        public bool Invalid;
    }

    sealed record ScheduledLine(Service Service, Stop[] Stops)
    {
        public readonly List<(ushort Start, ushort Calendar, ushort Profile)> Runs = [];
        public readonly Dictionary<string, ushort> Profiles = new(StringComparer.Ordinal);
    }

    static Calendar ReadCalendar(Dictionary<string, string> r)
    {
        int mask = 0;
        for (int i = 0; i < 7; i++)
            mask |= r[Days[(i + 1) % 7]] switch
            {
                "1" => 1 << i,
                "0" => 0,
                _ => throw new InvalidDataException("Invalid day mask")
            };
        var first = DateOnly.ParseExact(r["start_date"], "yyyyMMdd");
        var last = DateOnly.ParseExact(r["end_date"], "yyyyMMdd");
        if (first > last || first.Year < 2000 || last.Year > 2099)
            throw new InvalidDataException("Expected 2000–2099 calendar dates in order");
        return new(int.Parse(r["start_date"]), int.Parse(r["end_date"]), mask);
    }

    static Stop? ReadStop(Dictionary<string, string> r, double lat, double lon, double scale)
    {
        var s = r["centroid"];
        int left = s.IndexOf('['), right = s.IndexOf(']'), comma = s.IndexOf(',', left + 1);
        if (left < 0 || comma <= left || right <= comma ||
            !double.TryParse(s.AsSpan(left + 1, comma - left - 1), NumberStyles.Float, null, out var x) ||
            !double.TryParse(s.AsSpan(comma + 1, right - comma - 1), NumberStyles.Float, null, out var y) ||
            !(x is > 34 and < 42 && y is > 53 and < 58) ||
            string.IsNullOrWhiteSpace(r["stop_name"])) return null;
        return new(checked((int)Math.Round((x - lon) * scale)), checked((int)Math.Round((lat - y) * 111320)),
                   r["stop_name"], r["stop_id"]);
    }

    static int Distance(Stop a, Stop b)
    {
        double dx = a.X - b.X, dy = a.Y - b.Y;
        return (int)Math.Round(Math.Sqrt(dx * dx + dy * dy));
    }

    static bool Validate(Run trip, ref int tooFast)
    {
        var calls = trip.Visits;
        if (trip.Invalid || calls.Count is < 2 or > 255) return false;
        calls.Sort((a, b) => a.Order.CompareTo(b.Order));
        if (calls[^1].Minute - calls[0].Minute > 255) return false;
        // Moscow reports whole minutes. Allow one minute of rounding over any
        // contiguous span, not one extra minute per stop. Reject the entire trip
        // if even straight segments would require a speed above 110 km/h.
        const int metresPerHour = 110000;
        int excess = 0, minimum = 0;
        for (int j = 1; j < calls.Count; j++)
        {
            var a = calls[j - 1]; var b = calls[j];
            int distance = Distance(a.Stop, b.Stop);
            if (a.Order >= b.Order || a.Minute > b.Minute || distance is 0 or > 30000) return false;
            excess += distance * 60 - (b.Minute - a.Minute) * metresPerHour;
            if (excess - minimum > metresPerHour) { tooFast++; return false; }
            minimum = Math.Min(minimum, excess);
        }
        return true;
    }

    List<ScheduledLine> Patterns(byte[] map, Dictionary<Calendar, ushort> calendars)
    {
        using var r = new BinaryReader(new MemoryStream(map));
        if (map.Length != 112 || !r.ReadBytes(4).AsSpan().SequenceEqual("WLD1"u8) || r.ReadInt32() != 1)
            throw new InvalidDataException("Invalid WLD1 projection");
        double lat = r.ReadDouble(), lon = r.ReadDouble(), scale = r.ReadDouble();
        if (!(Math.Abs(lat) < 90 && Math.Abs(lon) <= 180 && scale > 0 && scale <= 111320))
            throw new InvalidDataException("Invalid projection");
        var agencies = Rows("agency").ToDictionary(t => t["agency code"], t => t["agency_timezone"]);
        if (agencies.Count == 0 || agencies.Values.Any(s => s != "Europe/Moscow"))
            throw new InvalidDataException("Expected Europe/Moscow");
        var stops = Rows("stops").ToDictionary(t => t["stop_id"], t => ReadStop(t, lat, lon, scale));
        // Codes belong to the Moscow CSV schema, not the general GTFS route_type list.
        var services = Rows("routes")
            .Where(t => t["type of route"] is "3" or "0" or "5" && agencies.ContainsKey(t["agency code"]) &&
                        !string.IsNullOrWhiteSpace(t["route_short_name"]))
            .ToDictionary(t => t["route_id"], t => new Service(uint.Parse(t["route_id"]),
                t["route_short_name"].Trim(), t["type of route"] switch { "3" => 3, "0" => 4, _ => 5 }));
        var dates = Rows("calendar").ToDictionary(t => t["service_id"], ReadCalendar);
        var runs = new Dictionary<string, Run>();
        foreach (var t in Rows("trips"))
        {
            if (t["trip_type"].Length != 0 || !services.TryGetValue(t["route_id"], out var service) ||
                !dates.TryGetValue(t["service_id"], out var calendar) || calendar.Mask == 0) continue;
            runs.Add(t["trip_id"], new(service, calendar));
        }
        foreach (var t in Rows("stop_times"))
        {
            if (!runs.TryGetValue(t["trip_id"], out var run) || run.Invalid) continue;
            int seconds = ReadTime(t["arrival_time"]);
            if (seconds < 0 || seconds % 60 != 0 || ReadTime(t["departure_time"]) != seconds ||
                t["trip_type"].Length != 0 || t["interval"].Length != 0 || t["pickup_type"] is not ("" or "0") ||
                !int.TryParse(t["stop_sequence"], NumberStyles.None, null, out int order) ||
                !stops.TryGetValue(t["stop_id"], out var stop) || stop is null)
            {
                run.Invalid = true;
                continue;
            }
            run.Visits.Add(new(order, seconds / 60, stop));
        }

        // A service may have several short turns. Different stop sequences are never combined.
        var patterns = new Dictionary<(uint, string), ScheduledLine>();
        int tooFast = 0;
        foreach (var run in runs.Values)
        {
            if (!Validate(run, ref tooFast)) continue;
            var key = (run.Service.Id, string.Join('/', run.Visits.Select(v => v.Stop.Code)));
            if (!patterns.TryGetValue(key, out var line))
                patterns.Add(key, line = new(run.Service, run.Visits.Select(v => v.Stop).ToArray()));
            if (!calendars.TryGetValue(run.Calendar, out ushort cal))
                calendars.Add(run.Calendar, cal = checked((ushort)calendars.Count));
            var visits = run.Visits;
            ushort start = checked((ushort)visits[0].Minute);
            string profile = string.Create(visits.Count, visits, (span, list) =>
            {
                for (int i = 0; i < list.Count; i++) span[i] = (char)(list[i].Minute - list[0].Minute);
            });
            if (!line.Profiles.TryGetValue(profile, out ushort index))
                line.Profiles.Add(profile, index = checked((ushort)line.Profiles.Count));
            line.Runs.Add((start, cal, index));
        }
        if (patterns.Count == 0) throw new InvalidDataException("No valid scheduled services");
        var result = patterns.Values.OrderBy(l => l.Service.Id).ToList();
        foreach (var line in result) line.Runs.Sort();
        int exported = result.Sum(l => l.Runs.Count);
        if (exported < runs.Count / 2)
            Console.Error.WriteLine("Внимание! Менее половины рейсов пригодны для экспорта. Проверьте версии таблиц.");
        Console.WriteLine($"input_runs={runs.Count} exported_runs={exported} too_fast={tooFast} " +
            $"routes={result.Select(l => l.Service.Id).Distinct().Count()} patterns={result.Count} calendars={calendars.Count}");
        Console.WriteLine($"bus={result.Count(l => l.Service.Kind == 3)} tram={result.Count(l => l.Service.Kind == 4)} " +
            $"trolleybus={result.Count(l => l.Service.Kind == 5)}");
        return result;
    }

    public int Export(string network, string output, string[] pbf)
    {
        byte[] map = File.ReadAllBytes(Path.Combine(network, "map.bin"));
        var model = RailTable.Load(Path.Combine(network, "transit.bin"));
        if (pbf.Length != 0) model.RemoveCityServices(pbf);
        var calendars = new Dictionary<Calendar, ushort>();
        var scheduled = Patterns(map, calendars);
        model.RemoveDuplicates(scheduled);
        int first = model.Lines.Count;
        model.Append(scheduled);
        var trn = model.Serialize();
        var sch = Timetable(map, trn, first, calendars, scheduled);
        Directory.CreateDirectory(output);
        string dest = Path.Combine(output, "scheduled.bin"), times = Path.Combine(output, "schedule.bin");
        string suffix = "." + Guid.NewGuid().ToString("N") + ".tmp";
        try
        {
            File.WriteAllBytes(dest + suffix, trn);
            File.WriteAllBytes(times + suffix, sch);
            File.Move(dest + suffix, dest, true);
            File.Move(times + suffix, times, true);
        }
        finally { File.Delete(dest + suffix); File.Delete(times + suffix); }
        Console.WriteLine($"scheduled.bin={trn.Length} schedule.bin={sch.Length} first={first} lines={model.Lines.Count}");
        return 0;
    }
}
