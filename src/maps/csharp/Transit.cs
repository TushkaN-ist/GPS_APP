using System.Diagnostics;
using System.Globalization;
using System.Text;
using Tags = System.Collections.Generic.Dictionary<string,string>;

namespace Maps;

// TRN1 stores directed PTv2 stop sequences. No timetable, reverse journey
// or transfer between nearby stations is inferred. See docs/Transit.md.
internal static partial class Transit
{
    const int Metro = 1, Train = 2, Bus = 3, Tram = 4, Trolleybus = 5;
    const int Bicycle = 1, Paid = 2, Duration = 4, Loop = 8;
    const int Board = 1, Alight = 2, NoBike = 4;
    // Keep in sync with rail_load in src/psp/nav/rail.inc. The 24-byte header
    // is read separately, only the payload is allocated as one block.
    const int MaxStations = 65_535, MaxLines = 65_535, MaxCalls = 1_000_000, MaxPayload = 16 * 1024 * 1024;

    static bool Yes(string value) => value is "yes" or "1" or "true";
    static bool Closed(Tags t) => t.GetValueOrDefault("access") is "private" or "no" or "employees" or "permit" ||
        t.GetValueOrDefault("foot") is "no" or "private" || Yes(t.GetValueOrDefault("disused")) ||
        Yes(t.GetValueOrDefault("abandoned")) || Yes(t.GetValueOrDefault("construction")) ||
        Yes(t.GetValueOrDefault("proposed")) || Yes(t.GetValueOrDefault("locked"));
    static bool BikeBan(Tags t) => t.ContainsKey("bicycle:conditional") ||
        t.TryGetValue("bicycle", out var b) && !Yes(b) && b is not ("designated" or "permissive");
    static bool MoscowTrain(Tags t)
    {
        if (t.GetValueOrDefault("service") != "commuter") return false;
        var op = t.GetValueOrDefault("operator");
        return t.GetValueOrDefault("network") switch
        {
            "МЦД" => op is "АО «ЦППК»" or "АО «МТППК»" or "АО «ЦППК»;АО «МТППК»" &&
                     t.GetValueOrDefault("ref") is "D1" or "D2" or "D3" or "D4" or "D4А" &&
                     t.GetValueOrDefault("name", "").StartsWith("МЦД-", StringComparison.Ordinal),
            "Московский метрополитен" => op == "ОАО «РЖД»" && t.GetValueOrDefault("ref") == "14" &&
                                          t.GetValueOrDefault("wikidata") == "Q26856861",
            _ => false
        };
    }

    internal static int Kind(Tags t)
    {
        if (t.GetValueOrDefault("type") != "route" || Closed(t) || t.GetValueOrDefault("passenger") == "no")
            return 0;
        string route = t.GetValueOrDefault("route");
        string version = t.GetValueOrDefault("public_transport:version");
        if (route is "bus" or "tram" or "trolleybus")
        {
            if (version is not (null or "1" or "2") ||
                t.GetValueOrDefault("service") is "school" or "private" or "charter" ||
                t.GetValueOrDefault("access") is "customers" or "students" || Yes(t.GetValueOrDefault("school")))
                return 0;
            return route == "bus" ? Bus : route == "tram" ? Tram : Trolleybus;
        }
        if (version != "2") return 0;
        if (route == "subway") return Metro;
        if (route != "train" || t.GetValueOrDefault("service") is not ("regional" or "commuter")) return 0;
        string name = t.GetValueOrDefault("name", "").ToLowerInvariant();
        if (name.Contains("дизел") || name.Contains("дальнего следования") || name.Contains("diesel") ||
            t.GetValueOrDefault("electrified") == "no" || t.GetValueOrDefault("traction") == "diesel") return 0;
        if (MoscowTrain(t) || name.Contains("электропоезд") || name.Contains("электричк") ||
            t.GetValueOrDefault("traction") == "electric" || Yes(t.GetValueOrDefault("electric"))) return Train;
        return 0;
    }

    static int Flags(Tags t, int kind)
    {
        int flags = t.GetValueOrDefault("fee") == "no" && !t.ContainsKey("charge") ? 0 : Paid;
        if (kind <= Train && !BikeBan(t) && (t.ContainsKey("bicycle") || kind == Train && MoscowTrain(t)))
            flags |= Bicycle;
        return flags;
    }

    // OSM duration is minutes, HH:MM or HH:MM:SS, not decimal hours.
    internal static int Seconds(string duration)
    {
        if (string.IsNullOrEmpty(duration)) return 0;
        string[] fields = duration.Split(':');
        if (fields.Length > 3) return 0;
        int seconds = 0;
        for (int i = 0; i < fields.Length; i++)
        {
            if (!int.TryParse(fields[i], NumberStyles.None, CultureInfo.InvariantCulture, out int n) ||
                n > (i == 0 ? 1440 : 59)) return 0;
            seconds = seconds * 60 + n;
        }
        if (fields.Length < 3) seconds *= 60;
        return seconds <= 86400 ? seconds : 0;
    }

    sealed record Station(long Key, int X, int Y, string Name, bool BikeBan);
    sealed record Stop(Station Station, int Flags, OsmPoint Point);
    readonly record struct Call(ushort Station, ushort Flags, int Metres, int Seconds);
    readonly record struct Line(int First, int Count, int Kind, int Flags, string Ref, uint Id);

    static double Metres(OsmPoint a, OsmPoint b)
    {
        double x = (b.Lon - a.Lon) * Math.Cos((a.Lat + b.Lat) * Math.PI / 360);
        double y = b.Lat - a.Lat;
        return Math.Sqrt(x * x + y * y) * 111320;
    }

    static bool IsStop(OsmMember m) => m.Role is "stop" or "stop_entry_only" or "stop_exit_only";
    static bool Track(OsmMember m) => m.Type == 'w' && m.Role is "" or "forward" or "backward";
    static bool Passenger(OsmNode n) =>
        n.Tags.GetValueOrDefault("public_transport") is "stop_position" or "station" ||
        n.Tags.GetValueOrDefault("railway") is "station" or "halt" or "stop";
    static bool Entrance(OsmNode n) =>
        n.Tags.GetValueOrDefault("entrance") is "main" or "yes" or "entrance" ||
        n.Tags.GetValueOrDefault("railway") is "subway_entrance" or "train_station_entrance";

    sealed partial class Builder(Projection grid)
    {
        readonly Dictionary<long,OsmRelation> routes = [], areas = [], areaByStop = [];
        readonly Dictionary<long,OsmNode> nodes = [];
        readonly Dictionary<long,long[]> tracks = [];
        readonly Dictionary<long,OsmPoint> points = [];
        readonly Dictionary<long,Station> anchors = [];
        readonly Dictionary<long,ushort> indices = [];
        readonly List<Station> stations = [];
        readonly List<Line> lines = [];
        readonly List<Call> calls = [];
        int measured, entrances;

        public bool Read(string[] files)
        {
            // Deliberately avoid loading all road coordinates into RAM.
            foreach (string file in files)
                Osm.Read(file, locations: false, relation: r =>
                {
                    int kind = Kind(r.Tags);
                    if (kind != 0 && r.Members.Count(m => IsStop(m) || kind >= Bus && IsPlatform(m)) >= 2)
                        routes.TryAdd(r.Id, r);
                    if (r.Tags.GetValueOrDefault("public_transport") == "stop_area") areas.TryAdd(r.Id, r);
                });
            if (routes.Count == 0) return false;
            var stops = routes.Values.Where(r => Kind(r.Tags) <= Train).SelectMany(r => r.Members).Where(IsStop)
                .Where(m => m.Type == 'n').Select(m => m.Id).ToHashSet();
            var ids = new HashSet<long>(stops);
            var platforms = new HashSet<long>();
            foreach (var route in routes.Values.Where(r => Kind(r.Tags) >= Bus))
                foreach (var m in route.Members)
                    if (IsStop(m) || IsPlatform(m))
                    {
                        if (m.Type == 'n') ids.Add(m.Id);
                        if (m.Type == 'w' && IsPlatform(m)) platforms.Add(m.Id);
                    }
            foreach (var area in areas.Values.OrderBy(r => r.Id))
            {
                bool used = false;
                foreach (var m in area.Members)
                {
                    if (m.Type == 'n' && ids.Contains(m.Id) && (m.Role == "" || IsStop(m) || IsPlatform(m)))
                        surfaceAreas.TryAdd(m.Id, area);
                    if (m.Type == 'w' && platforms.Contains(m.Id)) surfaceAreas.TryAdd(-m.Id, area);
                    if (m.Type == 'n' && stops.Contains(m.Id) && m.Role is "" or "stop")
                    {
                        areaByStop.TryAdd(m.Id, area);
                        used = true;
                    }
                }
                if (used)
                    foreach (var m in area.Members)
                        if (m.Type == 'n') ids.Add(m.Id);
            }
            areas.Clear();
            var ways = routes.Values.SelectMany(r => r.Members).Where(Track).Select(m => m.Id).ToHashSet();
            ways.UnionWith(platforms);
            foreach (string file in files)
                Osm.Read(file, locations: false, wayIds: ways, way: w =>
                {
                    if (platforms.Contains(w.Id)) platformWays.TryAdd(w.Id, w);
                    else if (w.Nodes.Length >= 2 && (w.Tags.ContainsKey("highway") ||
                        w.Tags.GetValueOrDefault("railway") is "rail" or "subway" or "light_rail" or "tram"))
                        tracks.TryAdd(w.Id, w.Nodes.Select(p => p.Id).ToArray());
                });
            var needed = new HashSet<long>(ids);
            foreach (var rail in tracks.Values) needed.UnionWith(rail);
            foreach (var w in platformWays.Values) needed.UnionWith(w.Nodes.Select(n => n.Id));
            foreach (string file in files)
                Osm.Read(file, locations: false, nodeIds: needed, node: n =>
                {
                    points.TryAdd(n.Id, new OsmPoint(n.Id, n.Lat, n.Lon));
                    if (ids.Contains(n.Id)) nodes.TryAdd(n.Id, n);
                });
            ReadPlatforms();
            foreach (var r in routes.Values.OrderBy(r => Kind(r.Tags) >= Bus)
                         .ThenBy(r => r.Tags.GetValueOrDefault("public_transport:version") != "2")
                         .ThenBy(r => r.Id)) Add(r);
            return lines.Count != 0;
        }

        // Share stops only through an explicit stop_area. Pick the public
        // entrance closest to the representative station, then the station
        // point. Without an area, use the actual named passenger stop.
        Station Anchor(OsmNode stop)
        {
            areaByStop.TryGetValue(stop.Id, out var area);
            long key = area != null ? -area.Id : stop.Id;
            if (anchors.TryGetValue(key, out var saved)) return saved;
            if (area != null && Closed(area.Tags)) return null;
            var nearby = area == null ? [] : area.Members.Where(m => m.Type == 'n')
                .Select(m => nodes.GetValueOrDefault(m.Id)).Where(n => n != null && !Closed(n.Tags) &&
                    Metres(points[stop.Id], points[n.Id]) <= 1000).OrderBy(n => n.Id).ToArray();
            var station = nearby.FirstOrDefault(n => n.Tags.GetValueOrDefault("public_transport") == "station" ||
                n.Tags.GetValueOrDefault("railway") is "station" or "halt") ?? stop;
            var entry = nearby.Where(n => Entrance(n) &&
                n.Tags.GetValueOrDefault("entrance") is not ("exit" or "emergency" or "service" or "no") &&
                n.Tags.GetValueOrDefault("access") is not ("customers" or "delivery"))
                .MinBy(n => Metres(points[station.Id], points[n.Id]));
            string name = station.Tags.GetValueOrDefault("name") ?? area?.Tags.GetValueOrDefault("name") ??
                          stop.Tags.GetValueOrDefault("name");
            if (string.IsNullOrWhiteSpace(name)) return null;
            var p = entry ?? station;
            var (x, y) = grid.Project(p.Lat, p.Lon);
            if (x < -Graph.WideHalf || x >= Graph.WideHalf || y < -Graph.WideHalf || y >= Graph.WideHalf) return null;
            if (entry != null) entrances++;
            bool noBike = BikeBan(station.Tags) || entry != null && BikeBan(entry.Tags) || area != null && BikeBan(area.Tags);
            return anchors[key] = new(key, x, y, name, noBike);
        }

        Stop Resolve(OsmMember m, int kind)
        {
            if (m.Type != 'n' || !nodes.TryGetValue(m.Id, out var n) || !Passenger(n) ||
                Closed(n.Tags) || n.Tags.GetValueOrDefault(kind == Metro ? "subway" : "train") == "no") return null;
            var station = Anchor(n);
            if (station == null) return null;
            int flags = m.Role switch { "stop_entry_only" => Board, "stop_exit_only" => Alight, _ => Board | Alight };
            if (station.BikeBan || BikeBan(n.Tags)) flags |= NoBike;
            return new(station, flags, points[n.Id]);
        }

        // Measure the segment only when the ordered track members form a
        // continuous chain of known nodes between the two stop positions.
        Dictionary<(long,long),int> TrackLengths(OsmRelation route, HashSet<long> stops)
        {
            var parts = route.Members.Where(Track).Select(m => tracks.GetValueOrDefault(m.Id)).ToArray();
            var lengths = new Dictionary<(long,long),int>();
            long previous = 0, last = 0;
            double length = 0;
            for (int i = 0; i < parts.Length; i++)
            {
                var ids = parts[i];
                if (ids == null) { previous = last = 0; continue; }
                bool reverse = previous == ids[^1];
                if (!reverse && previous != ids[0])
                {
                    previous = last = 0;
                    if (i + 1 < parts.Length && parts[i+1] is { } next)
                        reverse = ids[0] == next[0] || ids[0] == next[^1];
                }
                for (int j = 0; j < ids.Length; j++)
                {
                    long id = ids[reverse ? ids.Length - j - 1 : j];
                    if (id == previous) continue;
                    if (!points.TryGetValue(id, out var p)) { previous = last = 0; continue; }
                    if (last != 0) length += Metres(points[previous], p);
                    previous = id;
                    if (!stops.Contains(id)) continue;
                    if (last != 0 && last != id && length is > 0 and < 500000)
                        lengths.TryAdd((Math.Min(last, id), Math.Max(last, id)), (int)Math.Round(length));
                    last = id;
                    length = 0;
                }
            }
            return lengths;
        }

        void Add(OsmRelation route)
        {
            int kind = Kind(route.Tags);
            var sequence = kind >= Bus ? SurfaceStops(route, kind).ToArray() :
                route.Members.Where(IsStop).Select(m => Resolve(m, kind)).ToArray();
            if (kind >= Bus && route.Tags.GetValueOrDefault("public_transport:version") != "2" &&
                !LegacyOrder(route, sequence)) return;
            var lengths = TrackLengths(route, sequence.Where(s => s != null).Select(s => s.Point.Id).ToHashSet());
            var stops = new List<Stop>();
            Stop lastNamed = null;
            int maxGap = kind switch { Metro => 25000, Train => 150000, Bus => 30000, _ => 10000 };
            foreach (var stop in sequence)
            {
                if (stop == null || stops.Count > 0 && (stops[^1].Station.Key == stop.Station.Key ||
                    Metres(stops[^1].Point, stop.Point) > maxGap || lastNamed != null && lastNamed != stops[^1] &&
                    (lastNamed.Station.Key == stop.Station.Key || Metres(lastNamed.Point, stop.Point) > maxGap)))
                {
                    Emit();
                    stops.Clear();
                    lastNamed = null;
                }
                if (stop != null) stops.Add(stop);
                if (stop != null && (stop.Flags & (Board | Alight)) != 0) lastNamed = stop;
            }
            Emit();

            void Emit()
            {
                if (stops.Count < 2 || stops.Count > ushort.MaxValue) return;
                int first = stops.FindIndex(s => (s.Flags & Board) != 0);
                int last = stops.FindLastIndex(s => (s.Flags & Alight) != 0);
                if (first < 0 || last <= first) return;
                int count = last - first + 1;
                int published = 0;
                for (int k = first; k <= last; k++)
                    if ((stops[k].Flags & (Board | Alight)) != 0) published++;
                int flags = Flags(route.Tags, kind);
                bool complete = count == sequence.Length;
                if (complete && stops[first].Station.Key == stops[last].Station.Key) flags |= Loop;
                var metres = new int[count];
                long total = 0;
                for (int k = 0; k < count - 1; k++)
                {
                    var a = stops[first+k].Point;
                    var b = stops[first+k+1].Point;
                    double direct = Metres(a, b);
                    if (!lengths.TryGetValue((Math.Min(a.Id,b.Id), Math.Max(a.Id,b.Id)), out var distance) ||
                        distance < direct * 0.99 || distance > direct * 3 + 1000)
                        distance = Math.Max(1, (int)Math.Round(direct *
                            (kind switch { Metro => 1.08, Train => 1.12, Tram => 1.15, _ => 1.20 })));
                    else measured++;
                    total += metres[k] = distance;
                }
                int seconds = complete ? Seconds(route.Tags.GetValueOrDefault("duration")) : 0;
                int speed = kind switch { Metro => 34, Train => 48, Tram => 18, Trolleybus => 16, _ => 20 };
                if (seconds >= count * 10 && total * 3.6 / seconds >= 6 &&
                    total * 3.6 / seconds <= (kind >= Bus ? 90 : 160)) flags |= Duration;
                else seconds = 0;
                string label = route.Tags.GetValueOrDefault("ref") ?? route.Tags.GetValueOrDefault("name") ??
                               route.Id.ToString(CultureInfo.InvariantCulture);
                lines.Add(new(calls.Count, published, kind, flags, label, checked((uint)route.Id)));
                if (lines.Count > MaxLines || calls.Count + published > MaxCalls)
                    throw new InvalidDataException("Too many TRN1 lines or stops.");
                long distanceSoFar = 0;
                int timeSoFar = 0;
                for (int k = 0; k < count; k++)
                {
                    var stop = stops[first+k];
                    int duration = 0;
                    if (k + 1 < count)
                    {
                        distanceSoFar += metres[k];
                        duration = seconds == 0
                            ? Math.Max(30, (int)Math.Round(metres[k] * 3.6 / speed))
                            : Math.Clamp((int)Math.Round((double)distanceSoFar * seconds / total) - timeSoFar,
                                         1, seconds - timeSoFar - (count - k - 2));
                        timeSoFar += duration;
                    }
                    if ((stop.Flags & (Board | Alight)) == 0)
                    {
                        // Only known in-bounds surface calls reach this
                        // branch. Missing members split the sequence above.
                        var prev = calls[^1];
                        calls[^1] = prev with { Metres = prev.Metres + metres[k], Seconds = prev.Seconds + duration };
                        continue;
                    }
                    if (!indices.TryGetValue(stop.Station.Key, out ushort index))
                    {
                        if (stations.Count == MaxStations) throw new InvalidDataException("Too many TRN1 stations.");
                        indices[stop.Station.Key] = index = (ushort)stations.Count;
                        stations.Add(stop.Station);
                    }
                    calls.Add(new(index, (ushort)stop.Flags, metres[k], duration));
                }
            }
        }

        public void Write(string output)
        {
            var offsets = new Dictionary<string,int>();
            using var names = new MemoryStream();
            int Name(string text, int limit)
            {
                text = text.Replace('\0', ' ').ReplaceLineEndings(" ").Trim();
                Span<byte> bytes = stackalloc byte[96];
                Encoding.UTF8.GetEncoder().Convert(text, bytes[..limit], true, out _, out int n, out _);
                string value = Encoding.UTF8.GetString(bytes[..n]);
                if (offsets.TryGetValue(value, out int old)) return old;
                int offset = checked((int)names.Length);
                names.Write(bytes[..n]);
                names.WriteByte(0);
                return offsets[value] = offset;
            }
            int[] stationNames = stations.Select(s => Name(s.Name, 95)).ToArray();
            int[] lineNames = lines.Select(l => Name(l.Ref, 47)).ToArray();
            long bytes = 24L + stations.Count * 12 + lines.Count * 16 + calls.Count * 12 + names.Length;
            if (bytes - 24 > MaxPayload) throw new InvalidDataException("TRN1 payload exceeds 16 MiB.");
            string path = Path.GetFullPath(output), temp = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
            Directory.CreateDirectory(Path.GetDirectoryName(path));
            try
            {
                using (var w = new BinaryWriter(File.Create(temp)))
                {
                    w.Write("TRN1"u8); w.Write(1); w.Write(stations.Count); w.Write(lines.Count);
                    w.Write(calls.Count); w.Write((int)names.Length);
                    for (int i = 0; i < stations.Count; i++)
                    {
                        w.Write(stations[i].X); w.Write(stations[i].Y); w.Write(stationNames[i]);
                    }
                    for (int i = 0; i < lines.Count; i++)
                    {
                        var l = lines[i];
                        w.Write(l.First); w.Write((ushort)l.Count); w.Write((byte)l.Kind); w.Write((byte)l.Flags);
                        w.Write(lineNames[i]); w.Write(l.Id);
                    }
                    foreach (var c in calls)
                    {
                        w.Write(c.Station); w.Write(c.Flags); w.Write(c.Metres); w.Write(c.Seconds);
                    }
                    names.WriteTo(w.BaseStream);
                }
                File.Move(temp, path, true);
            }
            finally { File.Delete(temp); }
            Console.WriteLine($"{output}\t{stations.Count}\t{lines.Count}\t{calls.Count}\t{bytes}\t" +
                $"{lines.Count(l=>l.Kind==Metro)}\t{lines.Count(l=>(l.Flags & Bicycle)!=0)}\t{measured}\t{entrances}\t" +
                $"{lines.Count(l=>l.Kind==Bus)}\t{lines.Count(l=>l.Kind==Tram)}\t{lines.Count(l=>l.Kind==Trolleybus)}");
        }
    }

    internal static bool Build(string[] files, Projection grid, string output)
    {
        var data = new Builder(grid);
        if (!data.Read(files)) return false;
        data.Write(output);
        return true;
    }

    internal static void Run(string[] args)
    {
        NetworkIndex.Run(args, "transit", "output\tstations\tlines\tcalls\tbytes\tmetro\tbicycle\tmeasured\tentrances\tbus\ttram\ttrolleybus",
            (files,grid,output) => { if (!Build(files, grid, output)) Console.WriteLine($"{output}\t0"); });
        if (args[0] != "--atlas") return;
        using var proc = Process.GetCurrentProcess();
        Console.WriteLine($"Peak working set: {proc.PeakWorkingSet64} bytes");
    }
}
