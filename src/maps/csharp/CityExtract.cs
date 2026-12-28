using System.Globalization;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using XY = (int X, int Y);

namespace Maps;

// Legacy city fixtures use the GPS1 format and a separate raster tile pass.
// geometry.json remains usable as input to the standalone tiles command.
internal static class CityExtract
{
    internal const int HalfW = 16384, HalfH = 12288;
    static bool Inside(XY p) => p.X >= -HalfW && p.X < HalfW && p.Y >= -HalfH && p.Y < HalfH;

    internal static void Run(string[] args)
    {
        string input = null, dest = "build", source = null, city = "Тольятти";
        Projection projection = new(53.536, 49.41);
        double[] demo = [53.5152, 49.2672, 53.5246, 49.3062];
        for (int i = 0; i < args.Length; i++)
        {
            string Next() => ++i < args.Length ? args[i] : throw new ArgumentException("Missing option value.");
            double Number() => double.Parse(Next(), CultureInfo.InvariantCulture);
            switch (args[i])
            {
                case "--out": dest = Next(); break;
                case "--city": city = Next(); break;
                case "--source": source = Next(); break;
                case "--center": projection = new(Number(), Number()); break;
                case "--demo": demo = [Number(), Number(), Number(), Number()]; break;
                default:
                    if (input != null || args[i].StartsWith('-')) throw new ArgumentException("Unexpected argument " + args[i]);
                    input = args[i];
                    break;
            }
        }
        if (input == null) throw new ArgumentException("Specify an input OSM PBF file.");
        if (!(Math.Abs(projection.Lat) <= 80 && Math.Abs(projection.Lon) <= 179)
            || Encoding.UTF8.GetByteCount(city) is 0 or > 31)
            throw new ArgumentException("Invalid centre or name longer than 31 UTF-8 bytes.");
        var start = projection.Project(demo[0], demo[1]);
        var end = projection.Project(demo[2], demo[3]);
        if (!Inside(start) || !Inside(end))
            throw new ArgumentException("Both demo points must be inside the map. Use --demo LAT1 LON1 LAT2 LON2.");

        var coords = new List<XY>();
        var ids = new Dictionary<long, int>();
        var access = new Dictionary<long, int>();
        var rules = new HashSet<TurnRule>();
        var edges = new List<(int A, int B, int Dm, int Modes, int Kind, long Way)>();
        var roads = new List<(int Kind, string Name, List<XY> Points)>();
        var areas = new List<(string Kind, List<XY[]> Rings)>();
        var places = new List<(string Name, XY Point)>();
        string timestamp = Osm.Header(input).Timestamp;
        Console.WriteLine("Source: " + timestamp);

        XY Project(OsmPoint pt) => projection.Project(pt.Lat, pt.Lon);
        Osm.Read(input, node: point =>
        {
            XY p = projection.Project(point.Lat, point.Lon);
            if (!Inside(p)) return;
            int mask = Profiles.NodeAccess(point.Tags);
            if (mask != Profiles.All) access[point.Id] = mask;
            if (point.Tags.GetValueOrDefault("place") is "suburb" or "village" or "town" or "city"
                && point.Tags.TryGetValue("name", out string name)) places.Add((name, p));
        }, relation: relation =>
        {
            if (relation.Tags.GetValueOrDefault("type") == "restriction")
                rules.UnionWith(RoadsTurns.Restrictions(relation));
        }, way: way =>
        {
            if (!way.Tags.TryGetValue("highway", out var highway)) return;
            var (forward, backward) = Profiles.Directions(way.Tags);
            if ((forward | backward) == 0) return;
            int kind = Profiles.RoadClass(highway);
            string name = way.Tags.GetValueOrDefault("name", "");
            long? previous = null;
            List<XY> line = null;
            void Finish()
            {
                if (line?.Count > 1) roads.Add((kind, name, line));
                line = null;
                previous = null;
            }
            foreach (var n in way.Nodes)
            {
                if (!n.Valid) { Finish(); continue; }
                XY p = Project(n);
                if (!Inside(p)) { Finish(); continue; }
                (line ??= new()).Add(p);
                if (!ids.TryGetValue(n.Id, out int b))
                {
                    ids.Add(n.Id, b = coords.Count);
                    coords.Add(p);
                }
                if (previous is long last && last != n.Id)
                {
                    int mask = access.GetValueOrDefault(last, Profiles.All) & access.GetValueOrDefault(n.Id, Profiles.All);
                    int a = ids[last];
                    int dm = Graph.Distance(coords[a].X - p.X, coords[a].Y - p.Y);
                    if (dm > ushort.MaxValue) throw new InvalidDataException($"Edge longer than 6.55 km on way {way.Id}");
                    if ((mask & forward) != 0) edges.Add((a, b, dm, mask & forward, kind, way.Id));
                    if ((mask & backward) != 0) edges.Add((b, a, dm, mask & backward, kind, way.Id));
                }
                previous = n.Id;
            }
            Finish();
        }, area: area =>
        {
            string kind = Profiles.AreaClass(area.Tags);
            if (kind == null) return;
            foreach (var poly in area.Polygons)
            {
                if (poly.Outer.Length == 0 || (kind == "block" && !Inside(Project(poly.Outer[0])))) continue;
                var outer = poly.Outer.Select(Project).ToArray();
                if (!outer.Any(Inside)) continue;
                var rings = new List<XY[]> { outer };
                foreach (var hole in poly.Holes) rings.Add(hole.Select(Project).ToArray());
                areas.Add((kind, rings));
            }
        }, areaFilter: tags => Profiles.AreaClass(tags) != null);

        if (edges.Count is 0 or > 300000 || ids.Count > 150000)
            throw new InvalidDataException("Graph empty or exceeds PSP budget.");
        edges.Sort();
        var via = rules.Select(r => r.Via).Distinct().Where(ids.ContainsKey).ToDictionary(id => id, id => ids[id]);
        var turns = new RoadsTurns(via, ids.Count);
        for (int i = 0; i < edges.Count; i++)
        {
            var edge = edges[i];
            turns.Record(i, edge.A, edge.B, edge.Way, edge.Modes);
        }
        var bans = turns.Bans(rules);
        if (bans.Length > 50000) throw new InvalidDataException("Too many turn restrictions for a GPS1 graph.");
        Console.WriteLine($"{ids.Count} nodes, {edges.Count} edges, {bans.Length} banned transitions, {roads.Count} lines, {areas.Count} areas");

        Directory.CreateDirectory(dest);
        using (var graph = new BinaryWriter(File.Create(Path.Combine(dest, "graph.bin"))))
        {
            graph.Write("GPS1"u8);
            graph.Write(ids.Count);
            graph.Write(edges.Count);
            graph.Write(bans.Length);
            graph.Write(projection.Lat);
            graph.Write(projection.Lon);
            graph.Write(projection.Scale);
            byte[] title = new byte[32];
            Encoding.UTF8.GetBytes(city, title);
            graph.Write(title);
            graph.Write(start.X);
            graph.Write(start.Y);
            graph.Write(end.X);
            graph.Write(end.Y);
            int cursor = 0;
            for (int i = 0; i < coords.Count; ++i)
            {
                graph.Write((short)coords[i].X);
                graph.Write((short)coords[i].Y);
                graph.Write(cursor);
                while (cursor < edges.Count && edges[cursor].A == i) cursor++;
            }
            graph.Write(0);
            graph.Write(cursor);
            foreach (var edge in edges)
            {
                graph.Write(edge.B);
                graph.Write((ushort)edge.Dm);
                graph.Write((byte)edge.Modes);
                graph.Write((byte)edge.Kind);
            }
            foreach (var ban in bans)
            {
                graph.Write(ban.In);
                graph.Write(ban.Out);
                graph.Write(ban.Modes);
            }
        }

        using (var output = File.Create(Path.Combine(dest, "geometry.json")))
        using (var json = new Utf8JsonWriter(output))
        {
            void Point(XY point)
            {
                json.WriteStartArray();
                json.WriteNumberValue(point.X);
                json.WriteNumberValue(point.Y);
                json.WriteEndArray();
            }

            json.WriteStartObject();
            json.WriteStartArray("roads");
            foreach (var road in roads)
            {
                json.WriteStartArray();
                json.WriteNumberValue(road.Kind);
                json.WriteStringValue(road.Name);
                json.WriteStartArray();
                foreach (var p in road.Points) Point(p);
                json.WriteEndArray();
                json.WriteEndArray();
            }
            json.WriteEndArray();
            json.WriteStartArray("areas");
            foreach (var area in areas)
            {
                json.WriteStartArray();
                json.WriteStringValue(area.Kind);
                json.WriteStartArray();
                foreach (var ring in area.Rings)
                {
                    json.WriteStartArray();
                    foreach (var p in ring) Point(p);
                    json.WriteEndArray();
                }
                json.WriteEndArray();
                json.WriteEndArray();
            }
            json.WriteEndArray();
            json.WriteStartArray("places");
            foreach (var place in places)
            {
                json.WriteStartArray();
                json.WriteStringValue(place.Name);
                Point(place.Point);
                json.WriteEndArray();
            }
            json.WriteEndArray();
            json.WriteEndObject();
        }

        using var pbf = File.OpenRead(input);
        string digest = Convert.ToHexStringLower(SHA256.HashData(pbf));
        string attribution =
            FormattableString.Invariant($"{city} | {projection.Lat:R}, {projection.Lon:R}\n") +
            $"{Path.GetFileName(input)} | {timestamp}\nSHA-256 {digest}\n" +
            (string.IsNullOrEmpty(source) ? "" : source + "\n") +
            "© OpenStreetMap contributors | https://www.openstreetmap.org/copyright\n" +
            "Derived map database licensed under ODbL 1.0\nhttps://opendatacommons.org/licenses/odbl/1-0/\n";
        File.WriteAllText(Path.Combine(dest, "source.txt"), attribution.ReplaceLineEndings());
    }
}
