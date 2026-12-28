using System.Globalization;
using System.Runtime.InteropServices;
using System.Text.Json;

namespace Maps;

// OSM references and ways are spooled per input. The pack pass merges shared
// node IDs across extracts, then writes the little-endian region_ch graph.
internal static class Graph
{
    const int Half = 196608, MaxSegment = 6553, Batch = 500000;
    internal const int WideHalf = 786432;
    static readonly Projection Default = new(55.65, 37.6);
    static readonly string[] DefaultFiles = ["data/osm/moscow.osm.pbf", "data/osm/moscow_oblast.osm.pbf"];

    [StructLayout(LayoutKind.Sequential, Pack = 1)]
    readonly record struct Reference(long Id, int X, int Y);
    [StructLayout(LayoutKind.Sequential, Pack = 1)]
    readonly record struct Way(long Id, int Start, int Size, byte Forward, byte Backward, byte Kind, byte Pad);
    [StructLayout(LayoutKind.Sequential, Pack = 1)]
    readonly record struct Edge(int To, ushort Dm, byte Modes, byte Kind);
    [StructLayout(LayoutKind.Sequential, Pack = 1)]
    readonly record struct Arc(int From, Edge Edge, int Way);
    [StructLayout(LayoutKind.Sequential, Pack = 1)]
    struct Node(int x, int y)
    {
        public int X = x, Y = y, First = 0;
    }

    static bool Within(int x, int y, int half) => -half <= x && x < half && -half <= y && y < half;

    static BinaryWriter Writer(string file) =>
        new(new FileStream(file, FileMode.Create, FileAccess.Write, FileShare.None, 1 << 20));

    static T[] ReadArray<T>(string file) where T : unmanaged
    {
        using var f = File.OpenRead(file);
        int size = Marshal.SizeOf<T>();
        if (f.Length % size != 0) throw new InvalidDataException("Truncated road cache: " + file);
        var data = new T[checked((int)(f.Length / size))];
        for (int i = 0; i < data.Length; i += Batch)
            f.ReadExactly(MemoryMarshal.AsBytes(data.AsSpan(i, Math.Min(Batch, data.Length - i))));
        return data;
    }

    static int Extract(string[] files, string cache, Projection projection, int half, RoadSeason season, bool compare = false)
    {
        var seen = new HashSet<long>();
        var access = new Dictionary<long, int>();
        var rules = new HashSet<TurnRule>();
        int total = 0, invalid = 0, changed = 0;
        using var refs = Writer(Path.Combine(cache, "region_nodes.tmp"));
        using var ways = Writer(Path.Combine(cache, "region_ways.tmp"));
        foreach (var file in files)
        {
            Console.WriteLine("Reading " + file);
            Osm.Read(file, node: point =>
            {
                int mask = SeasonRoads.NodeAccess(point.Tags, season);
                if (compare && changed != Profiles.All && SeasonRoads.HasConditional(point.Tags))
                    changed |= mask ^ SeasonRoads.NodeAccess(point.Tags, RoadSeason.Winter);
                if (mask != Profiles.All) access[point.Id] = mask;
            }, relation: relation =>
            {
                if (relation.Tags.GetValueOrDefault("type") == "restriction")
                    rules.UnionWith(RoadsTurns.Restrictions(relation));
            }, way: way =>
            {
                if (seen.Contains(way.Id)) return;
                var (forward, backward) = SeasonRoads.Directions(way.Tags, season, out int kind);
                if (compare && changed != Profiles.All && SeasonRoads.MayChange(way.Tags))
                {
                    var (f, b) = SeasonRoads.Directions(way.Tags, RoadSeason.Winter, out _);
                    changed |= (forward ^ f) | (backward ^ b);
                }
                if ((forward | backward) == 0) return;
                seen.Add(way.Id);
                int start = total;
                void Finish()
                {
                    if (start == total) return;
                    ways.Write(way.Id);
                    ways.Write(start);
                    ways.Write(total - start);
                    ways.Write((byte)forward);
                    ways.Write((byte)backward);
                    ways.Write((byte)kind);
                    ways.Write((byte)0);
                    start = total;
                }
                foreach (var n in way.Nodes)
                {
                    if (n.Valid)
                    {
                        var (x, y) = projection.Project(n.Lat, n.Lon);
                        if (Within(x, y, half))
                        {
                            refs.Write(n.Id);
                            refs.Write(x);
                            refs.Write(y);
                            total = checked(total + 1);
                            continue;
                        }
                    }
                    Finish();
                    invalid++;
                }
                Finish();
            });
            Console.WriteLine($"{seen.Count:N0} ways, {total:N0} refs, {rules.Count:N0} restrictions, {invalid:N0} clipped references");
        }

        // Keep the first pass compatible with existing --cache and --resume data.
        using (var output = File.Create(Path.Combine(cache, "region_rules.tmp")))
        using (var json = new Utf8JsonWriter(output))
        {
            json.WriteStartArray();
            json.WriteStartArray();
            foreach (var (id, mask) in access)
            {
                json.WriteStartArray();
                json.WriteNumberValue(id);
                json.WriteNumberValue(mask);
                json.WriteEndArray();
            }
            json.WriteEndArray();
            json.WriteStartArray();
            foreach (var rule in rules)
            {
                json.WriteStartArray();
                json.WriteNumberValue(rule.Via);
                json.WriteNumberValue(rule.Source);
                json.WriteNumberValue(rule.Target);
                json.WriteStringValue(rule.Kind);
                json.WriteNumberValue(rule.Modes);
                json.WriteEndArray();
            }
            json.WriteEndArray();
            json.WriteEndArray();
        }
        File.WriteAllText(Path.Combine(cache, "region_center.tmp"),
            FormattableString.Invariant($"[{projection.Lat:R},{projection.Lon:R},{half},{(int)season}]"));
        return changed;
    }

    static TurnRule[] ReadRules(string cache, Projection projection, int half, RoadSeason season, out Dictionary<long,int> access)
    {
        string center = Path.Combine(cache, "region_center.tmp");
        using var doc = JsonDocument.Parse(File.Exists(center) ? File.ReadAllText(center) : "[55.65,37.6]");
        var c = doc.RootElement;
        if (c.GetArrayLength() <= 3 || c[3].GetInt32() != (int)season)
            throw new InvalidDataException("Cached graph has a different or unknown season. Re-run extraction.");
        if (c[0].GetDouble() != projection.Lat || c[1].GetDouble() != projection.Lon ||
            (c.GetArrayLength() > 2 ? c[2].GetInt32() : Half) != half)
            throw new InvalidDataException("Cached graph has a different projection. Re-run extraction with the same --center and --wide.");
        using var data = JsonDocument.Parse(File.ReadAllBytes(Path.Combine(cache, "region_rules.tmp")));
        access = new();
        foreach (var row in data.RootElement[0].EnumerateArray()) access[row[0].GetInt64()] = row[1].GetInt32();
        return data.RootElement[1].EnumerateArray().Select(r => new TurnRule(
            r[0].GetInt64(), r[1].GetInt64(), r[2].GetInt64(), r[3].GetString(), r[4].GetInt32())).ToArray();
    }

    // A duplicated OSM way can be incomplete in each extract. Only rebuild a
    // way when the union supplies more nodes, still splitting at unrepaired gaps.
    static void Stitch(string[] files, Projection projection, int half, ref Reference[] refs, ref Way[] ways)
    {
        var sizes = new Dictionary<long, int>(ways.Length);
        foreach (var way in ways) sizes[way.Id] = sizes.GetValueOrDefault(way.Id) + way.Size;
        var incomplete = new Dictionary<long, long[]>();
        foreach (var file in files)
            Osm.Read(file, locations: false, way: way =>
            {
                if (sizes.TryGetValue(way.Id, out int size)
                    && way.Nodes.Length > size && !incomplete.ContainsKey(way.Id))
                    incomplete.Add(way.Id, way.Nodes.Select(n => n.Id).ToArray());
            });
        if (incomplete.Count == 0) return;

        var ids = incomplete.Values.SelectMany(line => line).ToHashSet();
        var coords = new Dictionary<long, Reference>();
        foreach (var file in files)
            Osm.Read(file, nodeIds: ids, untaggedNodes: true, locations: false, node: node =>
            {
                if (!ids.Contains(node.Id)) return;
                var (x, y) = projection.Project(node.Lat, node.Lon);
                if (Within(x, y, half)) coords.TryAdd(node.Id, new(node.Id, x, y));
            });

        var changed = incomplete.Where(x => x.Value.Count(coords.ContainsKey) > sizes[x.Key])
                                .Select(x => x.Key).ToHashSet();
        if (changed.Count == 0) return;
        var meta = new Dictionary<long, Way>();
        int nextRef = 0, nextWay = 0;
        foreach (var way in ways)
        {
            if (changed.Contains(way.Id)) { meta[way.Id] = way; continue; }
            Array.Copy(refs, way.Start, refs, nextRef, way.Size);
            ways[nextWay++] = way with { Start = nextRef };
            nextRef += way.Size;
        }
        var added = new List<Reference>();
        var lines = new List<Way>();
        foreach (var id in changed.Order())
        {
            int start = added.Count;
            void Finish()
            {
                if (start == added.Count) return;
                lines.Add(meta[id] with { Start = nextRef + start, Size = added.Count - start });
                start = added.Count;
            }
            foreach (long point in incomplete[id])
            {
                if (coords.TryGetValue(point, out var item)) added.Add(item);
                else Finish();
            }
            Finish();
        }
        int count = nextRef + added.Count;
        Console.WriteLine($"Recovered {count - refs.Length:N0} road references on {changed.Count:N0} shared ways.");
        Array.Resize(ref refs, count);
        added.CopyTo(refs, nextRef);
        Array.Resize(ref ways, nextWay + lines.Count);
        lines.CopyTo(ways, nextWay);
    }

    // OSM IDs, not x/y coordinates, determine graph topology. For IDs present
    // more than once, use the location from the first input in the job.
    static (Node[] Nodes, int[] Index, byte[] Access, Dictionary<long,int> Via) IndexNodes(
        Reference[] refs, Dictionary<long,int> access, TurnRule[] rules)
    {
        var ids = new long[refs.Length];
        var order = new int[refs.Length];
        for (int i = 0; i < refs.Length; i++) { ids[i] = refs[i].Id; order[i] = i; }
        Array.Sort(ids, order);
        int count = 0;
        for (int i = 0; i < ids.Length; i++) if (i == 0 || ids[i] != ids[i - 1]) count++;
        var nodes = new Node[count];
        var allowed = new byte[count];
        var index = new int[order.Length];
        var via = new Dictionary<long,int>();
        var needed = rules.Select(r => r.Via).ToHashSet();
        int at = 0;
        for (int i = 0; i < ids.Length;)
        {
            long id = ids[i];
            int first = order[i];
            do
            {
                first = Math.Min(first, order[i]);
                index[order[i++]] = at;
            } while (i < ids.Length && ids[i] == id);
            nodes[at] = new(refs[first].X, refs[first].Y);
            allowed[at] = (byte)access.GetValueOrDefault(id, Profiles.All);
            if (needed.Contains(id)) via[id] = at;
            at++;
        }
        return (nodes, index, allowed, via);
    }

    internal static int Distance(int dx, int dy) =>
        Math.Max(1, (int)Math.Ceiling(10 * Math.Sqrt((double)dx * dx + (double)dy * dy)));

    readonly record struct Segment(int A, int B, int Way, int Modes, int Dm);

    // Keep the original batch order for equal-source arcs. Interpolated points
    // are unique to each long segment, even on bridges and crossing roads.
    static Node[] CreateArcs(string path, Way[] ways, Node[] nodes, int[] index, byte[] allowed, int limit)
    {
        using var output = Writer(path);
        var extra = new List<Node>();
        var main = new List<Segment>(Math.Min(Batch, index.Length));
        var pieces = new List<Segment>();

        void Emit(List<Segment> list, bool reverse)
        {
            foreach (var piece in list)
            {
                ref readonly var way = ref ways[piece.Way];
                int mask = piece.Modes & (reverse ? way.Backward : way.Forward);
                if (mask == 0) continue;
                int from = reverse ? piece.B : piece.A;
                int to = reverse ? piece.A : piece.B;
                if (from < nodes.Length) nodes[from].First++;
                else CollectionsMarshal.AsSpan(extra)[from - nodes.Length].First++;
                output.Write(from);
                output.Write(to);
                output.Write(checked((ushort)piece.Dm));
                output.Write((byte)mask);
                output.Write(way.Kind);
                output.Write(piece.Way);
            }
        }

        void Flush()
        {
            Emit(main, false);
            Emit(pieces, false);
            Emit(main, true);
            Emit(pieces, true);
            main.Clear();
            pieces.Clear();
        }

        int boundary = Batch;
        for (int w = 0; w < ways.Length; ++w)
        {
            var way = ways[w];
            for (int i = way.Start; i < way.Start + way.Size - 1; i++)
            {
                if (i >= boundary)
                {
                    Flush();
                    boundary = (i / Batch + 1) * Batch;
                }
                int a = index[i], b = index[i + 1];
                if (a == b) continue;
                int mask = allowed[a] & allowed[b];
                int x = nodes[a].X, y = nodes[a].Y;
                int dx = nodes[b].X - x, dy = nodes[b].Y - y;
                int length = Distance(dx, dy);
                if (length > limit * 10)
                {
                    // Reserve two metres for rounding both endpoints.
                    int count = (int)Math.Ceiling(length / ((limit - 2) * 10.0));
                    int px = x, py = y;
                    for (int k = 1; k < count; ++k)
                    {
                        int nx = x + (int)Math.Round((double)k * dx / count);
                        int ny = y + (int)Math.Round((double)k * dy / count);
                        int next = checked(nodes.Length + extra.Count);
                        extra.Add(new(nx, ny));
                        pieces.Add(new(a, next, w, mask, Distance(nx - px, ny - py)));
                        a = next;
                        px = nx;
                        py = ny;
                    }
                    length = Distance(nodes[b].X - px, nodes[b].Y - py);
                }
                main.Add(new(a, b, w, mask, length));
            }
        }
        Flush();
        var result = new Node[checked(nodes.Length + extra.Count + 1)];
        nodes.CopyTo(result, 0);
        extra.CopyTo(result, nodes.Length);
        if (extra.Count > 0) Console.WriteLine($"Added {extra.Count:N0} intermediate points on long segments.");
        return result;
    }

    static Edge[] SortArcs(string path, Node[] nodes, Way[] ways, RoadsTurns turns)
    {
        // Use the degree field first as a prefix sum, then as an insertion cursor.
        int total = 0;
        for (int i = 0; i < nodes.Length; i++)
        {
            int degree = nodes[i].First;
            nodes[i].First = total;
            total = checked(total + degree);
        }
        if (total == 0) throw new InvalidDataException("В выбранных файлах нет дорог с координатами.");
        var edges = new Edge[total];
        using var f = File.OpenRead(path);
        var buffer = new Arc[Math.Min(Batch, total)];
        for (int i = 0; i < total; i += Batch)
        {
            var chunk = buffer.AsSpan(0, Math.Min(Batch, total - i));
            f.ReadExactly(MemoryMarshal.AsBytes(chunk));
            foreach (ref readonly var arc in chunk)
            {
                int position = nodes[arc.From].First++;
                edges[position] = arc.Edge;
                turns.Record(position, arc.From, arc.Edge.To, ways[arc.Way].Id, arc.Edge.Modes);
            }
        }
        for (int i = nodes.Length - 1; i > 0; --i) nodes[i].First = nodes[i - 1].First;
        nodes[0].First = 0;
        return edges;
    }

    static (Node[] Nodes, Way[] Ways, Dictionary<long,int> Via, TurnRule[] Rules) Prepare(
        string cache, string[] files, string path, Projection projection, int half, int maxSegment, RoadSeason season)
    {
        var rules = ReadRules(cache, projection, half, season, out var access);
        var refs = ReadArray<Reference>(Path.Combine(cache, "region_nodes.tmp"));
        var ways = ReadArray<Way>(Path.Combine(cache, "region_ways.tmp"));
        if (refs.Length == 0) throw new InvalidDataException("В выбранных файлах нет дорог с координатами.");
        int end = 0;
        foreach (var way in ways)
        {
            if (way.Start != end || way.Size <= 0 || way.Size > refs.Length - end || way.Kind > 5)
                throw new InvalidDataException("Invalid road cache.");
            end += way.Size;
        }
        if (end != refs.Length) throw new InvalidDataException("Incomplete way cache.");
        if (files.Length > 1) Stitch(files, projection, half, ref refs, ref ways);
        Console.WriteLine($"Indexing {refs.Length:N0} road references...");
        var (nodes, index, allowed, via) = IndexNodes(refs, access, rules);
        Console.WriteLine($"{nodes.Length:N0} unique road nodes. Creating arcs...");
        return (CreateArcs(path, ways, nodes, index, allowed, maxSegment), ways, via, rules);
    }

    static void Pack(string dest, string[] files, string cache, Projection projection, int half, int maxSegment, RoadSeason season)
    {
        string path = Path.Combine(dest, "region_arcs.tmp");
        var (nodes, ways, via, rules) = Prepare(cache, files, path, projection, half, maxSegment, season);
        var turns = new RoadsTurns(via, nodes.Length);
        var edges = SortArcs(path, nodes, ways, turns);
        var bans = turns.Bans(rules);
        Console.WriteLine($"{nodes.Length - 1:N0} nodes, {edges.Length:N0} edges, {bans.Length:N0} banned transitions");
        string target = Path.Combine(dest, "raw.bin");
        using (var output = Writer(target + ".tmp"))
        {
            output.Write(nodes.Length - 1);
            output.Write(edges.Length);
            output.Write(bans.Length);
            output.Write(MemoryMarshal.AsBytes(nodes.AsSpan()));
            output.Write(MemoryMarshal.AsBytes(edges.AsSpan()));
            foreach (var ban in bans)
            {
                output.Write(ban.In);
                output.Write(ban.Out);
                output.Write(ban.Modes);
            }
        }
        File.Move(target + ".tmp", target, true);
    }

    static void Validate(Projection projection, int maxSegment)
    {
        if (!(projection.Lat is > -90 and < 90 && projection.Lon is >= -180 and <= 180))
            throw new ArgumentException("Invalid centre coordinates.");
        if (maxSegment < 3 || maxSegment > MaxSegment)
            throw new ArgumentException($"--max-segment must be between 3 and {MaxSegment} metres.");
    }

    internal static int Build(string[] files, string dest, Projection projection, int half, int maxSegment,
                              Action extracted, RoadSeason season = RoadSeason.Summer)
    {
        Validate(projection, maxSegment);
        Directory.CreateDirectory(dest);
        int changed = Extract(files, dest, projection, half, season, season == RoadSeason.Summer);
        extracted?.Invoke();
        Pack(dest, files, dest, projection, half, maxSegment, season);
        foreach (string part in new[] { "nodes", "ways", "center", "rules", "arcs" })
            File.Delete(Path.Combine(dest, $"region_{part}.tmp"));
        return changed;
    }

    internal static void Run(string[] args)
    {
        int half = Half, maxSegment = MaxSegment;
        bool resume = false, skipStitch = false, extractOnly = false;
        RoadSeason? selected = null;
        string dest = "build/moscow", cache = null;
        Projection projection = Default;
        var files = new List<string>();
        for (int i = 0; i < args.Length; i++)
        {
            string Next() => ++i < args.Length ? args[i] : throw new ArgumentException("Missing option value.");
            switch (args[i])
            {
                case "--wide": half = WideHalf; break;
                case "--no-winter":
                case "--winter":
                    if (selected.HasValue) throw new ArgumentException("Specify just one season.");
                    selected = args[i] == "--winter" ? RoadSeason.Winter : RoadSeason.Summer;
                    break;
                case "--center":
                    projection = new(double.Parse(Next(), CultureInfo.InvariantCulture), double.Parse(Next(), CultureInfo.InvariantCulture));
                    break;
                case "--out": dest = Next(); break;
                case "--cache": cache = Next(); break;
                case "--max-segment": maxSegment = int.Parse(Next(), CultureInfo.InvariantCulture); break;
                case "--resume": resume = true; break;
                case "--extract-only": extractOnly = true; break;
                case "--skip-stitch": skipStitch = true; break;
                default:
                    if (args[i].StartsWith('-')) throw new ArgumentException("Unknown option " + args[i]);
                    files.Add(args[i]);
                    break;
            }
        }
        Validate(projection, maxSegment);
        Directory.CreateDirectory(dest);
        string[] paths = files.Count != 0 ? files.ToArray() : DefaultFiles;
        var season = selected ?? RoadSeason.Summer;
        if (!resume && cache == null) Extract(paths, dest, projection, half, season);
        if (!extractOnly) Pack(dest, skipStitch ? [] : paths, cache ?? dest, projection, half, maxSegment, season);
    }
}
