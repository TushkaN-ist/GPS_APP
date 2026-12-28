namespace Maps;

internal static partial class Transit
{
    static bool IsPlatform(OsmMember m) => m.Role is "platform" or "platform_entry_only" or "platform_exit_only";
    static int Permission(OsmMember m) => m.Role switch
    {
        "stop_entry_only" or "platform_entry_only" => Board,
        "stop_exit_only" or "platform_exit_only" => Alight,
        _ => Board | Alight
    };

    sealed partial class Builder
    {
        // Use positive node IDs, negative way IDs. A surface stop_area may
        // include both sides of a highway and an underground station. Its
        // name is useful but it must not become a zero-cost interchange.
        readonly Dictionary<long,OsmRelation> surfaceAreas = [];
        readonly Dictionary<long,OsmWay> platformWays = [];

        // A pre-PTv2 relation may describe both directions in one member
        // list. Never reverse, sort or invent a return run. Check whether
        // the given stop order progresses along the ordered route ways.
        bool LegacyOrder(OsmRelation route, Stop[] sequence)
        {
            if (route.Members.Any(m => m.Type != 'w' && (m.Role.StartsWith("forward", StringComparison.Ordinal)
                || m.Role.StartsWith("backward", StringComparison.Ordinal)))) return false;
            var stops = sequence.Where(s => s != null).ToArray();
            if (stops.Length < 2) return false;
            var from = route.Tags.GetValueOrDefault("from");
            var to = route.Tags.GetValueOrDefault("to");
            bool directed = !string.IsNullOrWhiteSpace(from) && !string.IsNullOrWhiteSpace(to);
            if (directed && from != to && stops[0].Station.Name == to && stops[^1].Station.Name == from)
                return false;
            var ways = route.Members.Where(Track).Select(m => tracks.GetValueOrDefault(m.Id)).ToArray();
            if (ways.Length == 0) return directed;
            if (!directed && stops.Length < 3) return false;
            var segments = new List<(int X, int Y, int Dx, int Dy)>();
            for (int i = 0; i < ways.Length; ++i)
            {
                var ids = ways[i];
                if (ids == null) continue;
                bool reverse = i > 0 && ways[i-1] is { } prev && (prev[0] == ids[^1] || prev[^1] == ids[^1]) ||
                    i+1 < ways.Length && ways[i+1] is { } next && (next[0] == ids[0] || next[^1] == ids[0]);
                for (int k = 1; k < ids.Length; k++)
                {
                    int at = reverse ? ids.Length-k : k-1;
                    if (!points.TryGetValue(ids[at], out var p) ||
                        !points.TryGetValue(ids[at + (reverse ? -1 : 1)], out var q)) continue;
                    var (x, y) = grid.Project(p.Lat, p.Lon);
                    var (u, v) = grid.Project(q.Lat, q.Lon);
                    if ((x,y) != (u,v)) segments.Add((x,y,u-x,v-y));
                }
            }
            double previous = -1;
            foreach (var stop in stops)
            {
                var (x, y) = grid.Project(stop.Point.Lat, stop.Point.Lon);
                double nearest = 100 * 100, position = -1;
                for (int i = 0; i < segments.Count; ++i)
                {
                    var s = segments[i];
                    double a = x - s.X, b = y - s.Y, dx = s.Dx, dy = s.Dy;
                    double t = Math.Clamp((a*dx + b*dy) / (dx*dx + dy*dy), 0, 1);
                    double d = (a-t*dx)*(a-t*dx) + (b-t*dy)*(b-t*dy);
                    if (d < nearest) { nearest = d; position = i + t; }
                }
                if (position <= previous) return false;
                previous = position;
            }
            return true;
        }

        void ReadPlatforms()
        {
            foreach (var w in platformWays.Values)
            {
                var ids = w.Nodes.Select(p => p.Id).Distinct().ToArray();
                if (ids.Length < 2 || !ids.All(points.ContainsKey)) continue;
                var corners = ids.Select(id => points[id]).ToArray();
                var centre = new OsmPoint(-w.Id, corners.Average(p => p.Lat), corners.Average(p => p.Lon));
                var p = corners.MinBy(p => Metres(centre, p));
                points[-w.Id] = new(-w.Id, p.Lat, p.Lon);
                nodes[-w.Id] = new(-w.Id, p.Lat, p.Lon, w.Tags);
            }
        }

        OsmNode SurfaceNode(OsmMember m) => m.Type switch
        {
            'n' => nodes.GetValueOrDefault(m.Id),
            'w' when IsPlatform(m) => nodes.GetValueOrDefault(-m.Id),
            _ => null
        };

        static bool Contains(OsmRelation area, long id) => area.Members.Any(m =>
            m.Type == (id < 0 ? 'w' : 'n') && m.Id == Math.Abs(id));

        double PairDistance(OsmNode stop, OsmNode platform)
        {
            if (stop == null || platform == null) return double.PositiveInfinity;
            var a = surfaceAreas.GetValueOrDefault(stop.Id);
            var b = surfaceAreas.GetValueOrDefault(platform.Id);
            if (a != null && b != null && a.Id != b.Id && !Contains(a,platform.Id) && !Contains(b,stop.Id))
                return double.PositiveInfinity;
            double distance = Metres(points[stop.Id], points[platform.Id]);
            return distance <= (a != null && b != null ? 150 : 80) ? distance : double.PositiveInfinity;
        }

        IEnumerable<Stop> SurfaceStops(OsmRelation route, int kind)
        {
            var calls = route.Members.Where(m => IsStop(m) || IsPlatform(m)).ToArray();
            for (int i = 0; i < calls.Length; ++i)
            {
                var m = calls[i];
                var node = SurfaceNode(m);
                var platform = node;
                int permissions = Permission(m);
                if (i + 1 < calls.Length && IsStop(m) != IsStop(calls[i+1]))
                {
                    // Some relations place the platform first. Do not steal a
                    // closer match from the next stop when two pairs touch.
                    var next = SurfaceNode(calls[i+1]);
                    double gap = PairDistance(node, next);
                    if (double.IsFinite(gap) && (i + 2 == calls.Length ||
                        IsStop(m) != IsStop(calls[i+2]) || gap <= PairDistance(next, SurfaceNode(calls[i+2]))))
                    {
                        if (IsStop(m)) platform = next;
                        else node = next;
                        permissions &= Permission(calls[++i]);
                    }
                }
                yield return SurfaceCall(node, platform, kind, permissions);
            }
        }

        Stop SurfaceCall(OsmNode stop, OsmNode platform, int kind, int permissions)
        {
            if (stop == null || platform == null || permissions == 0) return null;
            string mode = kind == Bus ? "bus" : kind == Tram ? "tram" : "trolleybus";
            bool Allowed(OsmNode n) => !Closed(n.Tags) && n.Tags.GetValueOrDefault(mode) != "no" &&
                (n.Tags.GetValueOrDefault("public_transport") is "stop_position" or "station" or "platform" ||
                 n.Tags.GetValueOrDefault("highway") is "bus_stop" or "platform" ||
                 n.Tags.GetValueOrDefault("railway") is "tram_stop" or "platform" ||
                 n.Tags.GetValueOrDefault("amenity") == "bus_station");
            if (!Allowed(stop) || !Allowed(platform)) return null;
            var a = surfaceAreas.GetValueOrDefault(stop.Id);
            var b = surfaceAreas.GetValueOrDefault(platform.Id);
            if (a != null && Closed(a.Tags) || b != null && Closed(b.Tags)) return null;
            string name = platform.Tags.GetValueOrDefault("name") ?? stop.Tags.GetValueOrDefault("name") ??
                          b?.Tags.GetValueOrDefault("name") ?? a?.Tags.GetValueOrDefault("name");
            // A known, unnamed intermediate stop contributes geometry and
            // travel time but is never offered for boarding or alighting.
            if (string.IsNullOrWhiteSpace(name)) permissions = 0;
            var (x, y) = grid.Project(platform.Lat, platform.Lon);
            if (x < -Graph.WideHalf || x >= Graph.WideHalf || y < -Graph.WideHalf || y >= Graph.WideHalf) return null;
            long key = platform.Id > 0 ? long.MaxValue - platform.Id : long.MinValue - platform.Id;
            return new(new(key, x, y, name, true), permissions | NoBike, points[stop.Id]);
        }
    }
}
