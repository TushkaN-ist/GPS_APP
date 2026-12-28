using System.Globalization;
using NetTopologySuite.Coverage;
using NetTopologySuite.Geometries;
using NetTopologySuite.Operation.Polygonize;
using NetTopologySuite.Precision;

namespace Maps;

// M5 adjacent region boundaries. Simplify a single coverage so the two
// sides of a shared border use precisely the same vertices on the PSP.
internal static class HighwayBoundaries
{
    private static readonly (string Slug, string Source, long Id)[] Regions =
    [
        ("moscow", "moscow", 102269), ("moscow", "moscow_oblast", 51490),
        ("ryazan", "ryazan", 71950), ("mordovia", "mordovia", 72196),
        ("penza", "penza", 72182), ("ulyanovsk", "ulyanovsk", 72192),
        ("samara", "samara", 72194)
    ];

    private static HashSet<long> RelationWays(string path, long id)
    {
        HashSet<long> ids = null;
        Osm.Read(path, relation: relation =>
        {
            if (relation.Tags.GetValueOrDefault("admin_level") != "4")
                throw new InvalidDataException($"Unexpected administrative level for {id}");
            ids = relation.Members.Where(m => m.Type == 'w' && m.Role is "outer" or "inner" or "")
                .Select(m => m.Id).ToHashSet();
        }, locations: false, relationIds: [id]);
        if (ids == null || ids.Count == 0) throw new InvalidDataException($"Region {id} missing in {path}");
        return ids;
    }

    private static (string[] Names, Geometry[] Areas) ReadRegions(string root)
    {
        string Input(string region) => Path.Combine(root, $"{region}.osm.pbf");
        var regions = new Dictionary<string, HashSet<long>>();
        foreach (var (slug, source, id) in Regions)
        {
            if (!regions.TryGetValue(slug, out var ids)) regions[slug] = ids = new();
            // The city and the oblast form one region. Drop their internal edges.
            ids.SymmetricExceptWith(RelationWays(Input(source), id));
        }

        var grid = HighwayAddresses.Grid;
        var neededWays = regions.Values.SelectMany(ids => ids).ToHashSet();
        var neededPoints = new HashSet<long>();
        var ways = new Dictionary<long, long[]>();
        var points = new Dictionary<long, Coordinate>();
        // Keep only boundary node IDs in memory. Part of Mordovia's northern
        // boundary occurs only in the neighbouring Nizhny Novgorod extract.
        foreach (string source in Regions.Select(r => r.Source).Append("nizhny_novgorod"))
        {
            if (neededWays.Count == 0 && neededPoints.Count == 0) break;
            string path = Input(source);
            if (neededWays.Count != 0)
            {
                Osm.Read(path, way: way =>
                {
                    var refs = way.Nodes.Select(n => n.Id).ToArray();
                    ways[way.Id] = refs;
                    foreach (long id in refs)
                        if (!points.ContainsKey(id)) neededPoints.Add(id);
                }, locations: false, wayIds: neededWays);
                neededWays.ExceptWith(ways.Keys);
            }
            if (neededPoints.Count != 0)
            {
                Osm.Read(path, node: node =>
                {
                    points[node.Id] = new Coordinate((node.Lon - grid.Lon) * grid.Scale, (grid.Lat - node.Lat) * 111320);
                }, locations: false, untaggedNodes: true, nodeIds: neededPoints);
                neededPoints.ExceptWith(points.Keys);
            }
            Console.WriteLine($"{path}: {ways.Count} boundary ways, {points.Count} points collected");
        }
        if (neededWays.Count != 0 || neededPoints.Count != 0)
            throw new InvalidDataException($"Missing {neededWays.Count} boundary ways and {neededPoints.Count} nodes");

        var areas = new List<Geometry>();
        foreach (var (slug, ids) in regions)
        {
            var polygonizer = new Polygonizer(true);
            foreach (long id in ids.Order())
                polygonizer.Add(new LineString(ways[id].Select(p => points[p]).ToArray()));
            Geometry area = polygonizer.GetGeometry();
            if (polygonizer.GetCutEdges().Count != 0 || polygonizer.GetDangles().Count != 0 ||
                polygonizer.GetInvalidRingLines().Count != 0 || area.IsEmpty || !area.IsValid)
                throw new InvalidDataException($"Invalid or incomplete boundary for {slug}");
            areas.Add(area);
        }
        var result = areas.ToArray();
        if (!CoverageValidator.IsValid(result)) throw new InvalidDataException("Invalid shared borders between regions");
        return (regions.Keys.ToArray(), result);
    }

    private static void Save(string path, Geometry area)
    {
        var rings = new List<LineString>();
        for (int i = 0; i < area.NumGeometries; i++)
        {
            var polygon = (Polygon)area.GetGeometryN(i);
            rings.Add(polygon.ExteriorRing);
            for (int j = 0; j < polygon.NumInteriorRings; j++) rings.Add(polygon.GetInteriorRingN(j));
        }
        Directory.CreateDirectory(Path.GetDirectoryName(path));
        string temp = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try
        {
            using (var output = new BinaryWriter(File.Open(temp, FileMode.CreateNew, FileAccess.Write)))
            {
                output.Write("POL1"u8);
                output.Write(rings.Count);
                foreach (var ring in rings)
                {
                    // Implicit closure; outer rings and holes use the same even-odd rule.
                    int count = ring.NumPoints - 1;
                    if (count < 3 || !ring.IsClosed) throw new InvalidDataException("Invalid ring in " + path);
                    output.Write(count);
                    for (int i = 0; i < count; i++)
                    {
                        var p = ring.GetCoordinateN(i);
                        int half = HighwayAddresses.Half;
                        if (p.X < -half || p.Y < -half || p.X >= half || p.Y >= half)
                            throw new InvalidDataException("Boundary outside PSP grid in " + path);
                        output.Write(checked((int)p.X));
                        output.Write(checked((int)p.Y));
                    }
                }
            }
            File.Move(temp, path, true);
            Console.WriteLine($"{path}: {rings.Count} rings, {new FileInfo(path).Length} bytes");
        }
        finally { File.Delete(temp); }
    }

    internal static void Run(string[] args)
    {
        string root = "data/osm", output = "build/m5/data/maps";
        double tolerance = 100;
        for (int i = 0; i < args.Length; i += 2)
        {
            if (i + 1 == args.Length) throw new ArgumentException("Missing option value " + args[i]);
            switch (args[i])
            {
                case "--pbf-dir": root = args[i + 1]; break;
                case "--out": output = args[i + 1]; break;
                case "--tolerance": tolerance = double.Parse(args[i + 1], CultureInfo.InvariantCulture); break;
                default: throw new ArgumentException("Invalid argument " + args[i]);
            }
        }
        if (!double.IsFinite(tolerance) || tolerance < 0) throw new ArgumentException("Invalid tolerance");
        var (names, regions) = ReadRegions(root);
        var precision = new PrecisionModel(1);
        var areas = CoverageSimplifier.Simplify(regions, tolerance)
            .Select(g => GeometryPrecisionReducer.Reduce(g, precision)).ToArray();
        if (!CoverageValidator.IsValid(areas)) throw new InvalidDataException("Rounding changed shared boundaries");
        for (int i = 0; i < areas.Length; i++)
            if (areas[i].IsEmpty || !areas[i].IsValid || Math.Abs(areas[i].Area / regions[i].Area - 1) > 0.005)
                throw new InvalidDataException($"Excessive boundary simplification for {names[i]}");
        for (int i = 0; i < areas.Length; i++) Save(Path.Combine(output, names[i], "area.bin"), areas[i]);
    }
}
