namespace Maps;

// OSM represents a road crossing the antimeridian as two ways ending at
// different nodes. Require unambiguous endpoints at the exact same latitude.
internal static class DateLine
{
    const string West = "osm-chukotka-zapad", East = "osm-chukotka-vostok";
    sealed record End(long Node, long Way, string Highway, string Name, string Ref, int Modes);

    static Dictionary<double,End> Read(string path, double longitude)
    {
        var access = new Dictionary<long,int>();
        var ends = new Dictionary<double,End>();
        var restricted = new HashSet<long>();
        Osm.Read(path, node: node =>
        {
            int modes = node.Tags.ContainsKey("barrier") ? 0 : Profiles.NodeAccess(node.Tags);
            if (modes != Profiles.All) access[node.Id] = modes;
        }, way: way =>
        {
            var t = way.Tags;
            if (!t.TryGetValue("highway", out var highway)) return;
            var points = way.Nodes;
            for (int i = 0; i < points.Length; i++)
            {
                var point = points[i];
                if (point.Lon != longitude) continue;
                // Keep a null entry for a junction, a repeated latitude or an
                // unusable end. A second road must not override this rejection.
                if (ends.ContainsKey(point.Lat))
                {
                    ends[point.Lat] = null;
                    continue;
                }
                ends[point.Lat] = null;
                if (points.Length < 2 || (i != 0 && i != points.Length - 1) ||
                    points.Any(p => !p.Valid)) continue;
                var neighbor = points[i == 0 ? 1 : points.Length - 2];
                if (neighbor.Lon == longitude || Math.Sign(neighbor.Lon) != Math.Sign(longitude)) continue;
                var name = t.GetValueOrDefault("name", "");
                var reference = t.GetValueOrDefault("ref", "");
                if (string.IsNullOrWhiteSpace(name) && string.IsNullOrWhiteSpace(reference)) continue;
                // This list proposes candidates for both seasons. An exact
                // bidirectional snap is checked again on each active graph.
                var (sf, sb) = SeasonRoads.Directions(t,RoadSeason.Summer,out _);
                var (wf, wb) = SeasonRoads.Directions(t,RoadSeason.Winter,out _);
                int modes = ((sf & sb) | (wf & wb)) & access.GetValueOrDefault(point.Id, Profiles.All)
                    & access.GetValueOrDefault(neighbor.Id, Profiles.All);
                ends[point.Lat] = new(point.Id, way.Id, highway, name, reference, modes);
            }
        }, relation: relation =>
        {
            if (relation.Tags.GetValueOrDefault("type") != "restriction") return;
            foreach (var m in relation.Members)
                if (m.Role == "via" && m.Type is 'n' or 'w') restricted.Add(m.Type == 'n' ? m.Id : -m.Id);
        });
        return ends.Where(pair => pair.Value is End e && !restricted.Contains(e.Node) &&
            !restricted.Contains(-e.Way)).ToDictionary();
    }

    internal static void Append(string manifest, string output)
    {
        var paths = File.ReadLines(manifest).Skip(1).Select(line => line.Split('\t'))
            .Where(fields => fields.Length == 2 && fields[0] is West or East)
            .ToLookup(fields => fields[0], fields => fields[1]);
        if (paths[West].Count() != 1 || paths[East].Count() != 1) return;
        Append(West,paths[West].Single(),East,paths[East].Single(),output);
    }

    internal static void Append(string westId,string westFile,string eastId,string eastFile,string output)
    {
        var west = Read(westFile, 180);
        var east = Read(eastFile, -180);
        var existing = File.ReadLines(output).Where(line => line.StartsWith(westId + "\t" + eastId + "\t",
            StringComparison.Ordinal)).Select(line => line.Split('\t')[2]).ToHashSet(StringComparer.Ordinal);
        using var rows = File.AppendText(output);
        foreach (var (lat, w) in west.OrderByDescending(pair => Profiles.RoadClass(pair.Value.Highway))
                     .ThenBy(pair => pair.Key))
        {
            if (!east.TryGetValue(lat, out var e) || w.Highway != e.Highway ||
                w.Name != e.Name || w.Ref != e.Ref) continue;
            int modes = w.Modes & e.Modes;
            if (modes == 0 || existing.Contains(FormattableString.Invariant($"{w.Node}"))) continue;
            rows.WriteLine(FormattableString.Invariant(
                $"{westId}\t{eastId}\t{w.Node}\t{lat:F7}\t180.0000000\t{Profiles.RoadClass(w.Highway)}\t{modes}"));
            Console.WriteLine(FormattableString.Invariant(
                $"±180° {lat:F7} n{w.Node} w{w.Way} ↔ n{e.Node} w{e.Way} {w.Highway} {w.Name} {w.Ref} modes={modes}"));
        }
    }
}
