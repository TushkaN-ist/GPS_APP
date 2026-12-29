using System.Text;

namespace Maps;

// Stream little-endian WKB to the shared raster and vector compilers.
// Record prefix: uint64 OSM id, uint32 WKB bytes, uint8 layer, uint8 UTF-8 bytes.
internal static class RegionTiles
{
    private static readonly HashSet<string> Roads = new()
    {
        "cycleway", "pedestrian", "path", "footway", "steps", "bridleway", "track", "service",
        "living_street", "residential", "unclassified", "tertiary", "secondary", "primary",
        "trunk", "motorway", "busway", "road"
    };

    private static void Extract(string source, string destination, OsmNames names, Dictionary<string, string> restore, Tracks tracks = null)
    {
        int[] totals = new int[19];
        int bad = 0;
        using var writer = new BinaryWriter(destination == null ? Stream.Null : new FileStream(destination, FileMode.CreateNew, FileAccess.Write, FileShare.None, 1 << 20));

        byte[] Header(long id, int kind, int size, string name = "")
        {
            byte[] label = name.Length == 0 || Encoding.UTF8.GetByteCount(name) > 160 ? [] : Encoding.UTF8.GetBytes(name);
            if (label.Length != 0) StreetNames.Restore(restore, name);
            totals[kind]++;
            writer.Write(id);
            writer.Write(size);
            writer.Write((byte)kind);
            writer.Write((byte)label.Length);
            return label;
        }

        void Geometry(int type)
        {
            writer.Write((byte)1);
            writer.Write(type);
        }

        void Node(OsmNode n)
        {
            names?.Add('n', n.Id, n.Tags);
            int kind = n.Tags.GetValueOrDefault("place") switch
            {
                "city" => 18, "town" => 17, "village" => 16, "suburb" => 15, "hamlet" => 14, _ => 0
            };
            if (kind == 0 || !n.Tags.TryGetValue("name", out string name)) return;
            var label = Header(n.Id, kind, 21, name);
            Geometry(1); // Point
            writer.Write(n.Lon);
            writer.Write(n.Lat);
            writer.Write(label);
        }

        void Way(OsmWay way)
        {
            tracks?.Add(way);
            var tags = way.Tags;
            names?.Add('w', way.Id, tags);
            int kind;
            string name = "";
            if (tags.TryGetValue("highway", out var h) && Roads.Contains(h.EndsWith("_link", StringComparison.Ordinal) ? h[..^5] : h))
            {
                kind = 7 + Profiles.RoadClass(h);
                if (tags.TryGetValue("name", out var road)) name = StreetNames.Short(road);
            }
            else if (tags.GetValueOrDefault("waterway") is "river" or "stream" or "canal")
                kind = tags["waterway"] == "stream" ? 5 : 6;
            else return;
            var points = way.Nodes;
            // A clipped way may start outside the extract. Match osmium's first
            // valid coordinate, but never bridge missing nodes inside a line.
            int first = 0;
            while (first < points.Length && !points[first].Valid) first++;
            bool Duplicate(int i) => i > first && points[i].Lat == points[i-1].Lat && points[i].Lon == points[i-1].Lon;
            int count = 0;
            for (int i = first; i < points.Length; i++)
            {
                if (!points[i].Valid) { bad++; return; }
                if (!Duplicate(i)) count++;
            }
            if (count < 2) { bad++; return; }
            var label = Header(way.Id, kind, checked(9 + 16 * count), name);
            Geometry(2); // LineString
            writer.Write(count);
            for (int i = first; i < points.Length; i++)
            {
                if (Duplicate(i)) continue;
                writer.Write(points[i].Lon);
                writer.Write(points[i].Lat);
            }
            writer.Write(label);
        }

        void Ring(OsmPoint[] ring)
        {
            writer.Write(ring.Length);
            foreach (var p in ring)
            {
                writer.Write(p.Lon);
                writer.Write(p.Lat);
            }
        }

        void Area(OsmArea area)
        {
            int kind = Profiles.AreaClass(area.Tags) switch
            {
                "industrial" => 1, "green" => 2, "water" => 3, "block" => 4, _ => 0
            };
            if (kind == 0 || area.Polygons.Length == 0) return;
            int size = 9;
            checked
            {
                foreach (var poly in area.Polygons)
                {
                    size += 9 + 4 + 16 * poly.Outer.Length;
                    foreach (var hole in poly.Holes) size += 4 + 16 * hole.Length;
                }
            }
            Header(area.Id, kind, size);
            Geometry(6); // MultiPolygon
            writer.Write(area.Polygons.Length);
            foreach (var poly in area.Polygons)
            {
                Geometry(3); // Polygon
                writer.Write(1 + poly.Holes.Length);
                Ring(poly.Outer);
                foreach (var hole in poly.Holes) Ring(hole);
            }
        }

        Osm.Read(source, Node, Way, names == null ? null : r => names.Add('r', r.Id, r.Tags),
                 Area, areaFilter: tags => Profiles.AreaClass(tags) != null);
        Console.WriteLine($"{source}: [{string.Join(", ", totals)}] invalid geometries {bad}");
    }

    internal static void Build(string[] files, string[] outputs, string namesPath, Action<int> beforeFile, Projection? projection = null)
    {
        var tracks = projection is Projection grid && namesPath != null ? new Tracks(grid) : null;
        var restore = namesPath == null ? null : new Dictionary<string, string>();
        var names = namesPath == null ? null : new OsmNames();
        // Keep deterministic NAM1 voting for overlapping inputs; the native atlas
        // still reads the generated files in the caller's original order.
        int index = 0;
        foreach (int i in Enumerable.Range(0, files.Length).OrderBy(i => files[i], StringComparer.OrdinalIgnoreCase))
        {
            beforeFile?.Invoke(index++);
            if (outputs == null)
            {
                // Recreate exactly the same glyph aliases without writing
                // geometry or recompressing the installed map.
                Extract(files[i],null,names,restore);
                continue;
            }
            string temp = outputs[i] + "." + Guid.NewGuid().ToString("N") + ".tmp";
            try
            {
                Extract(files[i], temp, names, restore, tracks);
                File.Move(temp, outputs[i], true);
            }
            finally { File.Delete(temp); }
        }
        if (names != null) StreetNames.Pack(namesPath, names.Result(), restore);
        tracks?.Save(Path.ChangeExtension(namesPath, ".trk"));
    }

    internal static void Run(string[] args)
    {
        string work = "build/region";
        string tracksPath = null;
        Projection? projection = null;
        var files = new List<string>();
        for (int i = 0; i < args.Length; i++)
        {
            if (args[i] == "--work" && i + 1 < args.Length) work = args[++i];
            else if (args[i] == "--tracks" && i + 1 < args.Length) tracksPath = args[++i];
            else if (args[i] == "--center" && i + 2 < args.Length) projection = new Projection(double.Parse(args[++i]), double.Parse(args[++i]));
            else if (args[i].StartsWith('-')) throw new ArgumentException("Invalid argument " + args[i]);
            else files.Add(args[i]);
        }
        if (files.Count == 0) throw new ArgumentException("region_tiles [--work DIR] PBF...");
        if (tracksPath != null || projection != null)
        {
            if (tracksPath == null || projection is not Projection grid || !(Math.Abs(grid.Lat)<90 && Math.Abs(grid.Lon)<=180))
                throw new ArgumentException("region_tiles --tracks FILE --center LAT LON PBF...");
            string target = Path.GetFullPath(tracksPath);
            if (files.Any(f => string.Equals(Path.GetFullPath(f),target,StringComparison.OrdinalIgnoreCase)))
                throw new ArgumentException("Railway output would overwrite an input file");
            var tracks = new Tracks(grid);
            foreach (string file in files) Osm.Read(file,way:tracks.Add);
            if (!tracks.Save(target)) throw new InvalidDataException("No railway tracks in this area");
            return;
        }
        Directory.CreateDirectory(work);
        string[] outputs = files.Select(f => Path.Combine(work, Path.GetFileNameWithoutExtension(f) + ".geo")).ToArray();
        if (outputs.Distinct(StringComparer.OrdinalIgnoreCase).Count() != outputs.Length)
            throw new ArgumentException("Duplicate geometry output name");
        Build(files.ToArray(), outputs, null, null);
    }
}
