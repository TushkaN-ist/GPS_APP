namespace Maps;

// Assemble closed ways and complete multipolygon relations. Incomplete
// fragments at an extract boundary cannot be safely filled.
internal sealed class Areas(Action<OsmArea> emit, Func<Dictionary<string,string>,bool> filter)
{
    private sealed class Pending(OsmRelation relation, int count)
    {
        public readonly OsmRelation Relation = relation;
        public readonly List<OsmPoint[]> Lines = new(count);
        public int Left = count;
    }

    private readonly Dictionary<long,List<Pending>> wanted = new();
    public void Register(OsmRelation rel)
    {
        if (rel.Tags.GetValueOrDefault("type") is not ("multipolygon" or "boundary") ||
            filter?.Invoke(rel.Tags) == false) return;
        var ids = rel.Members.Where(m => m.Type == 'w' && m.Role is "" or "outer" or "inner")
                             .Select(m => m.Id).Distinct().ToArray();
        if (ids.Length == 0) return;
        var area = new Pending(rel, ids.Length);
        foreach (long id in ids)
        {
            if (!wanted.TryGetValue(id, out var group)) wanted[id] = group = new();
            group.Add(area);
        }
    }

    public void Add(OsmWay way)
    {
        OsmPoint[] points = way.Nodes;
        if (points.Length < 2) return;
        if (points.Length >= 4 && points[0].Id == points[^1].Id && way.Tags.Count > 0 &&
            way.Tags.GetValueOrDefault("area") != "no" && filter?.Invoke(way.Tags) != false &&
            points.All(p => p.Valid))
        {
            var ring = Clean(points);
            if (ring.Length >= 4)
            {
                if (RepeatedVertex(ring))
                {
                    var shapes = Assemble([ring]);
                    if (shapes.Length != 0) emit(new(way.Id * 2, true, shapes, way.Tags));
                }
                else if (SignedArea(ring) != 0 && !Crosses(ring))
                    emit(new(way.Id * 2, true, [new(Orient(ring, false), [])], way.Tags));
            }
        }
        if (!wanted.Remove(way.Id, out var groups) || points.Any(p => !p.Valid)) return;
        foreach (var group in groups)
        {
            group.Lines.Add(points);
            if (--group.Left != 0) continue;
            var polygons = Assemble(group.Lines);
            if (polygons.Length != 0)
                emit(new(group.Relation.Id * 2 + 1, false, polygons, group.Relation.Tags));
        }
    }

    private static bool Same(OsmPoint a, OsmPoint b) => a.Lat == b.Lat && a.Lon == b.Lon;
    private static OsmPoint[] Clean(OsmPoint[] ring)
    {
        for (int i = 1; i < ring.Length; i++)
        {
            if (!Same(ring[i-1], ring[i])) continue;
            var copy = new List<OsmPoint>(ring.Length) {ring[0]};
            foreach (var p in ring) if (!Same(copy[^1], p)) copy.Add(p);
            return copy.ToArray();
        }
        return ring;
    }

    private static bool RepeatedVertex(OsmPoint[] ring)
    {
        if (ring.Length < 20)
        {
            for (int i = 0; i < ring.Length - 1; i++)
                for (int j = 0; j < i; j++)
                    if (Same(ring[i], ring[j])) return true;
            return false;
        }
        var seen = new HashSet<(double,double)>();
        for (int i = 0; i < ring.Length-1; i++)
            if (!seen.Add((ring[i].Lon, ring[i].Lat))) return true;
        return false;
    }

    // Reject a bow-tie crossing without rejecting rings that meet at a vertex.
    // For long coastlines only compare segments whose longitude bounds overlap.
    private static bool Crosses(OsmPoint[] ring)
    {
        static double Side(OsmPoint a, OsmPoint b, OsmPoint p) =>
            (b.Lon-a.Lon)*(p.Lat-a.Lat) - (b.Lat-a.Lat)*(p.Lon-a.Lon);
        int n = ring.Length - 1;
        int[] order = n < 36 ? null : Enumerable.Range(0,n).OrderBy(i => Math.Min(ring[i].Lon,ring[i+1].Lon)).ToArray();
        for (int i = 0; i < n; i++)
        {
            int k = order?[i] ?? i;
            var a = ring[k]; var b = ring[k+1];
            for (int j = i+1; j < n; j++)
            {
                int l = order?[j] ?? j;
                var c = ring[l]; var d = ring[l+1];
                if (order != null && Math.Min(c.Lon,d.Lon) > Math.Max(a.Lon,b.Lon)) break;
                if (Math.Abs(k-l) == 1 || Math.Abs(k-l) == n-1 ||
                    Math.Min(a.Lat,b.Lat) > Math.Max(c.Lat,d.Lat) || Math.Min(c.Lat,d.Lat) > Math.Max(a.Lat,b.Lat)) continue;
                if (Side(a,b,c)*Side(a,b,d) < 0 && Side(c,d,a)*Side(c,d,b) < 0) return true;
            }
        }
        return false;
    }

    // A chain that revisits a vertex describes more than one ring. Pop the
    // completed cycle, preserving the shared vertex for the next cycle.
    private static bool Split(OsmPoint[] line, List<OsmPoint[]> rings)
    {
        var index = new Dictionary<(double,double),int>();
        var path = new List<OsmPoint>();
        foreach (var p in line)
        {
            if (index.TryGetValue((p.Lat,p.Lon), out int start))
            {
                if (path.Count - start >= 3)
                {
                    var ring = new OsmPoint[path.Count-start+1];
                    path.CopyTo(start, ring, 0, ring.Length-1);
                    ring[^1] = p;
                    if (Crosses(ring)) return false;
                    if (SignedArea(ring) != 0) rings.Add(ring);
                }
                for (int j = path.Count-1; j > start; j--) index.Remove((path[j].Lat,path[j].Lon));
                path.RemoveRange(start+1, path.Count-start-1);
            }
            else
            {
                index[(p.Lat,p.Lon)] = path.Count;
                path.Add(p);
            }
        }
        return path.Count <= 1;
    }

    // Adjacent inner rings may share an edge. Cancel paired segments before
    // joining the remaining pieces, so the shared edge isn't a hole boundary.
    private static List<OsmPoint[]> Boundary(List<OsmPoint[]> ways)
    {
        var edges = new Dictionary<(long,long),(int Way,int End)>();
        var cancelled = new HashSet<(int Way,int End)>();
        for (int i = 0; i < ways.Count; i++)
            for (int j = 1; j < ways[i].Length; j++)
            {
                long a = ways[i][j-1].Id, b = ways[i][j].Id;
                if (a == b) continue;
                var key = a < b ? (a,b) : (b,a);
                if (edges.Remove(key, out var previous))
                {
                    cancelled.Add(previous);
                    cancelled.Add((i,j));
                }
                else edges[key] = (i,j);
            }
        if (cancelled.Count == 0) return ways;
        var result = new List<OsmPoint[]>();
        for (int i = 0; i < ways.Count; i++)
        {
            var points = ways[i];
            int start = 0;
            for (int j = 1; j < points.Length; j++)
            {
                if (!cancelled.Contains((i,j))) continue;
                if (j - start > 1) result.Add(points[start..j]);
                start = j;
            }
            if (points.Length - start > 1) result.Add(points[start..]);
        }
        return result;
    }

    private static OsmPolygon[] Assemble(List<OsmPoint[]> ways)
    {
        ways = Boundary(ways);
        var endpoints = new Dictionary<long,List<int>>();
        void Link(long id, int index)
        {
            if (!endpoints.TryGetValue(id, out var parts)) endpoints[id] = parts = new();
            parts.Add(index);
        }
        for (int i = 0; i < ways.Count; i++)
        {
            Link(ways[i][0].Id, i);
            Link(ways[i][^1].Id, i);
        }
        var used = new bool[ways.Count];
        var rings = new List<OsmPoint[]>();
        for (int i = 0; i < ways.Count; i++)
        {
            if (used[i]) continue;
            var line = new List<OsmPoint>(ways[i]);
            used[i] = true;
            while (line[0].Id != line[^1].Id)
            {
                long end = line[^1].Id;
                int next = endpoints[end].FindIndex(j => !used[j]);
                if (next < 0) return [];
                int idx = endpoints[end][next];
                var part = ways[idx];
                used[idx] = true;
                bool reverse = part[0].Id != end;
                for (int j = 1; j < part.Length; j++) line.Add(reverse ? part[part.Length-1-j] : part[j]);
            }
            if (!Split(Clean(line.ToArray()), rings)) return [];
        }

        // Even nesting depths are solids, odd depths are holes. This also handles
        // islands inside holes and missing/incorrect member roles in OSM.
        var sorted = rings.OrderByDescending(r => Math.Abs(SignedArea(r))).ToArray();
        var holes = new List<OsmPoint[]>[sorted.Length];
        for (int i = 0; i < sorted.Length; i++)
        {
            int parent = i - 1;
            while (parent >= 0 && !Contains(sorted[parent], sorted[i])) parent--;
            if (parent < 0 || holes[parent] == null) holes[i] = new();
            else holes[parent].Add(Orient(sorted[i], true));
        }
        var result = new List<OsmPolygon>();
        for (int i = 0; i < holes.Length; i++)
            if (holes[i] != null) result.Add(new(Orient(sorted[i], false), holes[i].OrderBy(r => r[0].Lon).ThenBy(r => r[0].Lat).ToArray()));
        return result.OrderBy(p => p.Outer[0].Lon).ThenBy(p => p.Outer[0].Lat).ToArray();
    }

    private static double SignedArea(OsmPoint[] ring)
    {
        double area = 0;
        var p = ring[0];
        for (int i = 1; i < ring.Length; i++)
            area += (ring[i-1].Lon - p.Lon) * (ring[i].Lat - p.Lat) -
                    (ring[i].Lon - p.Lon) * (ring[i-1].Lat - p.Lat);
        return area;
    }

    private static OsmPoint[] Orient(OsmPoint[] ring, bool clockwise)
    {
        int n = ring.Length - 1, first = 0;
        for (int i = 1; i < n; i++)
            if (ring[i].Lon < ring[first].Lon || (ring[i].Lon == ring[first].Lon && ring[i].Lat < ring[first].Lat)) first = i;
        bool reverse = (SignedArea(ring) < 0) != clockwise;
        if (!reverse && first == 0) return ring;
        var result = new OsmPoint[n + 1];
        for (int j = 0; j <= n; j++) result[j] = ring[(first + (reverse ? n - j : j)) % n];
        return result;
    }

    private static bool Contains(OsmPoint[] ring, OsmPoint[] inner)
    {
        // A midpoint avoids ambiguous containment at a shared node.
        double lon = (inner[0].Lon + inner[1].Lon) / 2;
        double lat = (inner[0].Lat + inner[1].Lat) / 2;
        bool inside = false;
        for (int i = 1; i < ring.Length; i++)
        {
            var a = ring[i-1];
            var b = ring[i];
            if ((a.Lat > lat) != (b.Lat > lat) &&
                lon < a.Lon + (b.Lon-a.Lon) * (lat-a.Lat) / (b.Lat-a.Lat))
                inside = !inside;
        }
        return inside;
    }
}
