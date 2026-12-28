#nullable enable
// Offline timetable inspection and PSP export. All times are local to the feed.
using System.Globalization;
using System.IO.Compression;
using System.Text;
using System.Text.Json;

CultureInfo.CurrentCulture = CultureInfo.InvariantCulture;
Console.OutputEncoding = new UTF8Encoding(false);
#if RAIL_UPDATER
if (args.Length == 0)
{
    string dir = AppContext.BaseDirectory;
    int result = 0;
    try
    {
        Console.WriteLine("GPS Vector · Расписание Москвы и области");
        Console.WriteLine("Загрузка занимает около 25 минут. Прерванную загрузку можно продолжить в тот же день.");
        await Feed.RefreshRail(Path.Combine(dir, "data"), Path.Combine(dir, "data"),
            Path.Combine(dir, "data", "moscow-rail-stations.tsv"), Path.Combine(dir, "update"));
        Console.WriteLine("Закройте навигатор и распакуйте ZIP в PSP/GAME с заменой файлов.");
    }
    catch (Exception e)
    {
        Console.Error.WriteLine("Обновление не собрано. " + e.Message);
        result = 1;
    }
    if (!Console.IsInputRedirected)
    {
        Console.WriteLine("Нажмите Enter, чтобы закрыть окно.");
        Console.ReadLine();
    }
    return result;
}
#endif
try
{
    if (args is ["rail-refresh", var cache, var root, var stationList, var updates])
    {
        await Feed.RefreshRail(cache, root, stationList, updates);
        return 0;
    }
    if (args is ["rail", var sources, var network, var names, var snapshot, var destination])
    {
        Feed.BuildRail(sources, network, names, snapshot, destination);
        return 0;
    }
    if (args is ["export", var folder, var map, var output, .. var pbf])
        return new Feed(folder, true).Export(map, output, pbf);
    if (args is ["tgl", var file, var group, var stop, var clock])
        return Togliatti(file, group, stop, Seconds(clock));
    if (args is ["gtfs" or "moscow", var path, var date, var time, .. var fields] && fields.Length % 4 == 0)
    {
        var legs = fields.Chunk(4).Select(f => new Leg(f[0], f[1], f[2],
            int.Parse(f[3], NumberStyles.None))).ToArray();
        return new Feed(path, args[0] == "moscow").Check(DateOnly.ParseExact(date, "yyyy-MM-dd"), Seconds(time), legs);
    }
    Console.Error.WriteLine("""
        ScheduleCheck rail-refresh CACHE_FOLDER MAP_FOLDER STATIONS.tsv OUTPUT_FOLDER
        ScheduleCheck rail SCHEDULES_FOLDER MAP_FOLDER STATIONS.tsv yyyy-MM-dd OUTPUT_FOLDER
        ScheduleCheck export MOSCOW_FOLDER MAP_FOLDER OUTPUT_FOLDER [MOSCOW.osm.pbf ...]
        ScheduleCheck tgl ROUTE.json GROUP STOP HH:mm
        ScheduleCheck gtfs FEED.zip yyyy-MM-dd HH:mm [route_id from_stop_id to_stop_id walk_seconds]...
        ScheduleCheck moscow FOLDER yyyy-MM-dd HH:mm [route_code from_stop_code to_stop_code walk_seconds]...
        """);
    return 1;
}
catch (Exception e)
{
    Console.Error.WriteLine(e.Message);
    return 1;
}

static int Seconds(string time)
{
    var t = TimeOnly.ParseExact(time, ["H:mm", "H:mm:ss"], CultureInfo.InvariantCulture);
    return t.Hour * 3600 + t.Minute * 60 + t.Second;
}

static int Togliatti(string file, string label, string stop, int ready)
{
    using var json = JsonDocument.Parse(File.ReadAllBytes(file));
    var route = json.RootElement;
    var group = route.GetProperty("groups").EnumerateArray().Single(g => g.GetProperty("label").GetString() == label);
    if (label.StartsWith("Начало движения") || label.StartsWith("Окончание движения"))
        throw new InvalidDataException("Границы движения не задают рейсы.");
    var column = group.GetProperty("columns").EnumerateArray().Single(c => c.GetProperty("stop").GetString() == stop);
    Console.WriteLine($"{route.GetProperty("title")} | {route.GetProperty("date")} | {label} | {stop}");
    // Columns contain independent terminal departures, never pair them as arrivals.
    var next = column.GetProperty("times").EnumerateArray().Select(v => v.GetString())
        .Where(s => !string.IsNullOrWhiteSpace(s)).Select(s => Seconds(s!))
        .Where(t => t >= ready).DefaultIfEmpty(-1).Min();
    if (next < 0) { Console.WriteLine("Нет отправления до конца дня."); return 2; }
    Console.WriteLine($"Отправление {TimeSpan.FromSeconds(next):hh\\:mm\\:ss} | ожидание {next-ready} с");
    return 0;
}

record Leg(string Route, string From, string To, int Walk);
record Call(int Order, bool Entry, int Time, string Stop);
record Trip(string Route, string Service)
{
    internal List<Call> Calls { get; } = [];
    internal List<Timing> Times { get; } = [];
    internal bool Invalid;
    internal bool Matched;
}
readonly record struct Timing(int Order, int Arrival, int Departure);
record Ride(string Id, int Departure, int Arrival);

sealed partial class Feed(string path, bool moscow)
{
    // One service day may extend past midnight. Limit probes to 24 h and GTFS times below 48:00.
    const int Day = 86400;
    readonly HashSet<(string Service, int Offset)> active = [];
    static readonly string[] Days = ["sunday","monday","tuesday","wednesday","thursday","friday","saturday"];

    public int Check(DateOnly date, int start, Leg[] legs)
    {
        var timezones = Rows("agency").Select(r => r["agency_timezone"]).Distinct().ToArray();
        if (timezones.Length != 1 || timezones[0].Length == 0) throw new InvalidDataException("Expected one agency_timezone.");
        Console.WriteLine($"{date:yyyy-MM-dd} | {timezones[0]}");
        int invalid = 0;
        foreach (var r in Rows("calendar", optional: true))
        {
            var first = DateOnly.ParseExact(r["start_date"], "yyyyMMdd");
            var last = DateOnly.ParseExact(r["end_date"], "yyyyMMdd");
            if (first > last) { invalid++; continue; }
            for (int d = -1; d <= 1; d++)
            {
                var day = date.AddDays(d);
                if (day >= first && day <= last && r[Days[(int)day.DayOfWeek]] == "1")
                    active.Add((r["service_id"], d));
            }
        }
        foreach (var r in Rows("calendar_dates", optional: true))
        {
            int d = DateOnly.ParseExact(r["date"], "yyyyMMdd").DayNumber - date.DayNumber;
            if (d is < -1 or > 1) continue;
            var key = (r["service_id"], d);
            if (r["exception_type"] == "1") active.Add(key);
            else if (r["exception_type"] == "2") active.Remove(key);
            else throw new InvalidDataException("Invalid exception_type");
        }
        var routes = Rows("routes").ToDictionary(r => r["route_id"], r => r.GetValueOrDefault("route_short_name"));
        var stops = Rows("stops").ToDictionary(r => r["stop_id"], r => r.GetValueOrDefault("stop_name"));
        // Neither kind of frequency template is an individual scheduled trip.
        var templates = new HashSet<string>();
        int interval = 0;
        foreach (var row in Rows("frequencies", optional: true))
        {
            templates.Add(row["trip_id"]);
            if (row.GetValueOrDefault("exact_times") != "1") interval++;
        }
        var trips = new Dictionary<string, Trip>();
        var needed = legs.Select(l => l.Route).ToHashSet();
        int count = 0, today = 0;
        foreach (var r in Rows("trips"))
        {
            count++;
            var (id, route, service) = (r["trip_id"], r["route_id"], r["service_id"]);
            if (templates.Contains(id) || (moscow && r["trip_type"].Length != 0)) continue;
            if (active.Contains((service, 0))) today++;
            if (!routes.ContainsKey(route)) continue;
            if ((moscow && legs.Length == 0) || (needed.Contains(route) &&
                (active.Contains((service, -1)) || active.Contains((service, 0)) || active.Contains((service, 1)))))
                trips.Add(id, new(route, service));
        }
        Console.WriteLine($"routes={routes.Count} stops={stops.Count} trips={count} invalid_calendars={invalid} " +
            $"frequency_templates={templates.Count} interval_rows={interval} scheduled_trips_today={today}");
        if (invalid > 0) throw new InvalidDataException("Некорректные границы календаря. Расчёт остановлен.");
        if (legs.Length == 0)
        {
            if (moscow) LoadCalls(trips, legs, stops, date);
            return 0;
        }
        if (!moscow && legs.Length > 1)
        {
            using var zip = ZipFile.OpenRead(path);
            if (zip.GetEntry("transfers.txt") != null)
                throw new InvalidDataException("Проверка правил transfers.txt пока не поддерживается.");
        }
        foreach (var leg in legs)
        {
            if (!routes.ContainsKey(leg.Route) || !stops.ContainsKey(leg.From) || !stops.ContainsKey(leg.To))
                throw new InvalidDataException("Идентификатор линии или остановки отсутствует в выгрузке.");
        }
        if (trips.Count > 0) LoadCalls(trips, legs, stops, date);

        int arrival = start;
        foreach (var leg in legs)
        {
            int ready = checked(arrival + leg.Walk);
            var label = $"{routes[leg.Route]} | {stops[leg.From]} → {stops[leg.To]}";
            var best = Candidates(trips, leg, ready, start + Day)
                .OrderBy(t => t.Arrival).ThenBy(t => t.Departure).FirstOrDefault();
            if (best == null)
            {
                Console.WriteLine($"{label} | в окне поиска нет подходящего рейса с фиксированным временем.");
                return 2;
            }
            Console.WriteLine($"{label} | {best.Id} | переход {leg.Walk} с | ожидание {best.Departure-ready} с | " +
                $"{Stamp(best.Departure)} → {Stamp(best.Arrival)}");
            arrival = best.Arrival;
        }
        return 0;

        string Stamp(int t) => date.ToDateTime(TimeOnly.MinValue).AddSeconds(t).ToString("yyyy-MM-dd HH:mm:ss");
    }

    static int ReadTime(ReadOnlySpan<char> time)
    {
        if (time.Length is not (7 or 8) || time[^6] != ':' || time[^3] != ':' ||
            !int.TryParse(time[..^6], NumberStyles.None, null, out var h) || h >= 48 ||
            !int.TryParse(time[^5..^3], NumberStyles.None, null, out var m) || m >= 60 ||
            !int.TryParse(time[^2..], NumberStyles.None, null, out var s) || s >= 60) return -1;
        return h*3600 + m*60 + s;
    }

    // Reject a whole trip with broken times, even when both requested endpoints look plausible.
    static bool Ordered(List<Timing> times)
    {
        if (times.Count < 2) return false;
        times.Sort((a,b) => a.Order.CompareTo(b.Order));
        int previous = -1, last = 0;
        foreach (var t in times)
        {
            if (t.Order <= previous || t.Arrival < last || t.Departure < t.Arrival) return false;
            previous = t.Order;
            last = t.Departure;
        }
        return true;
    }

    void LoadCalls(Dictionary<string, Trip> trips, Leg[] legs, Dictionary<string,string?> stops, DateOnly date)
    {
        var endpoints = legs.SelectMany(l => new[] { l.From, l.To }).ToHashSet();
        int rows = 0, matched = 0;
        foreach (var r in Rows("stop_times"))
        {
            rows++;
            if (!trips.TryGetValue(r["trip_id"], out var trip)) continue;
            string stop = r["stop_id"];
            if (!stops.ContainsKey(stop)) { trip.Invalid = true; continue; }
            matched++;
            trip.Matched = true;
            if (trip.Invalid) continue;
            if ((moscow && (r["trip_type"].Length != 0 || r["interval"].Length != 0)) ||
                !int.TryParse(r["stop_sequence"], NumberStyles.None, null, out var order))
            {
                trip.Invalid = true;
                continue;
            }
            int arr = ReadTime(r["arrival_time"]), dep = ReadTime(r["departure_time"]);
            trip.Times.Add(new(order, arr, dep));
            if (!endpoints.Contains(stop) || r.GetValueOrDefault("timepoint") == "0") continue;
            if (r.GetValueOrDefault("pickup_type") is null or "" or "0") trip.Calls.Add(new(order, true, dep, stop));
            if (r.GetValueOrDefault("drop_off_type") is null or "" or "0") trip.Calls.Add(new(order, false, arr, stop));
        }
        foreach (var t in trips.Values) t.Invalid |= !Ordered(t.Times);
        if (legs.Length != 0) return;

        var joined = trips.Values.Where(t => t.Matched).ToArray();
        var daily = joined.Where(t => active.Contains((t.Service, 0))).ToArray();
        var usable = daily.Where(t => !t.Invalid).ToArray();
        Console.WriteLine($"stop_times={rows} joined_calls={matched} joined_trips={joined.Length} " +
            $"joined_trips_on_{date:yyyyMMdd}={daily.Length} joined_routes_today={daily.Select(t => t.Route).Distinct().Count()}");
        Console.WriteLine($"ordered_trips_today={usable.Length} ordered_routes_today={usable.Select(t => t.Route).Distinct().Count()}");
    }

    IEnumerable<Ride> Candidates(Dictionary<string, Trip> trips, Leg leg, int ready, int limit)
    {
        foreach (var (id, t) in trips)
        {
            if (t.Invalid || t.Route != leg.Route) continue;
            foreach (var from in t.Calls.Where(c => c.Entry && c.Stop == leg.From))
            foreach (var to in t.Calls.Where(c => !c.Entry && c.Stop == leg.To && c.Order > from.Order && c.Time >= from.Time))
            for (int d = -1; d <= 1; d++)
            {
                int dep = from.Time + d*Day, arr = to.Time + d*Day;
                if (dep >= ready && arr <= limit && active.Contains((t.Service, d))) yield return new(id, dep, arr);
            }
        }
    }

    static readonly Dictionary<string,string> MoscowFields = new(StringComparer.OrdinalIgnoreCase)
    {
        ["Trip code"]="trip_id", ["Stop code"]="stop_id", ["Stop name"]="stop_name", ["Route code"]="route_id",
        ["Number of the route"]="route_short_name", ["Code list of dates"]="service_id", ["Time zone"]="agency_timezone",
        ["Arrival time"]="arrival_time", ["Departure time"]="departure_time", ["Number stop"]="stop_sequence",
        ["Type landing"]="pickup_type", ["Type of trip"]="trip_type", ["Interval on the route"]="interval",
        ["Start date of trip"]="start_date", ["End date of trip"]="end_date"
    };

    // GTFS disallows embedded newlines. Reuse the current row while streaming large stop_times.
    IEnumerable<Dictionary<string, string>> Rows(string name, bool optional = false)
    {
        var table = name switch
        {
            "stop_times" => 60661, "stops" => 60662, "agency" => 60663, "routes" => 60664,
            "trips" => 60665, "calendar" => 60666, _ => 0
        };
        if (moscow && table == 0) yield break;
        using var zip = ZipFile.OpenRead(moscow ? Path.Combine(path, $"{table}CSV.zip") : path);
        var entry = moscow ? zip.Entries.Single(e => e.FullName.EndsWith(".csv", StringComparison.OrdinalIgnoreCase))
                           : zip.GetEntry(name + ".txt");
        if (entry == null && optional && !moscow) yield break;
        if (entry == null) throw new InvalidDataException("Missing " + name + ".txt");
        using var reader = new StreamReader(entry.Open(), new UTF8Encoding(false, true));
        char separator = moscow ? ';' : ',';
        var keys = Csv(reader.ReadLine() ?? throw new InvalidDataException(name), separator);
        if (moscow)
        {
            keys = keys.Select(k => MoscowFields.GetValueOrDefault(k, k.ToLowerInvariant())).ToArray();
            reader.ReadLine(); // Russian captions below the English header
        }
        var row = new Dictionary<string, string>();
        foreach (string key in keys) if (key.Length > 0) row.Add(key, "");
        while (reader.ReadLine() is string line)
        {
            if (string.IsNullOrWhiteSpace(line)) continue;
            var values = Csv(line, separator);
            if (values.Length != keys.Length) throw new InvalidDataException("Column count in " + name);
            for (int i = 0; i < keys.Length; i++) if (keys[i].Length != 0) row[keys[i]] = values[i];
            yield return row;
        }
    }

    static string[] Csv(string line, char separator)
    {
        if (!line.Contains('"')) return line.Split(separator);
        var fields = new List<string>();
        int i = 0;
        while (true)
        {
            int first = i;
            if (i < line.Length && line[i] == '"')
            {
                while (true)
                {
                    i = line.IndexOf('"', i + 1);
                    if (i < 0) throw new InvalidDataException("Unclosed CSV field.");
                    if (++i == line.Length || line[i] != '"') break;
                }
                fields.Add(line[(first + 1)..(i - 1)].Replace("\"\"", "\""));
            }
            else
            {
                while (i < line.Length && line[i] != separator) i++;
                fields.Add(line[first..i]);
            }
            if (i == line.Length) return fields.ToArray();
            if (line[i++] != separator) throw new InvalidDataException("Unexpected CSV character.");
        }
    }
}
