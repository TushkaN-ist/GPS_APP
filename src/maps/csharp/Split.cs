using System.Numerics;
using System.Runtime.InteropServices;

namespace Maps;

// Two scans of a sorted snapshot. Keep IDs and coarse geometry during planning,
// then re-read the tags and write only the objects selected by each part.
internal sealed class Split
{
    private const double U = 1e7, Km = 111.32;
    // Reserve two metres per side for the WLD1 integer projection.
    private const double Width = (2 * Graph.WideHalf - 4) / 1000d;
    private readonly record struct Box(int W, int S, int E, int N)
    {
        public static Box Empty => new(int.MaxValue, int.MaxValue, int.MinValue, int.MinValue);
        public bool Valid => E >= W && N >= S;
        public double Lat => ((double)N+S)/(2*U);
        public double Lon => ((double)E+W)/(2*U);
        public double Scale => Km * Math.Cos(Lat * Math.PI / 180);
        public double X => ((double)E-W)/U*Scale;
        public double Y => ((double)N-S)/U*Km;
        public bool Fits(double width) => Valid && E-(long)W <= 180*U && Math.Abs(Lat) < 90 && X <= width && Y <= width;
        public bool Contains(int x, int y) => W <= x && x <= E && S <= y && y <= N;
        public bool Hits(Box b) => W <= b.E && b.W <= E && S <= b.N && b.S <= N;
        public Box Add(Box b) => new(Math.Min(W,b.W), Math.Min(S,b.S), Math.Max(E,b.E), Math.Max(N,b.N));
        public Box Pad(double km)
        {
            double dx = U*Math.Max(0, Math.Min((Width-X)/2,km))/Scale;
            double dy = U*Math.Max(0, Math.Min((Width-Y)/2,km))/Km;
            return new((int)Math.Max(-180*U,W-dx), (int)Math.Max(-90*U,S-dy),
                       (int)Math.Min(180*U,E+dx), (int)Math.Min(90*U,N+dy));
        }
        public PbfHeader Header(string time) => new(time,W/U,E/U,S/U,N/U);
        public string Code => $"{(Lat < 0 ? 's' : 'n')}{Math.Abs(Lat)*100:0000}{(Lon < 0 ? 'w' : 'e')}{Math.Abs(Lon)*100:00000}";
    }

    private struct Node(int x, int y)
    {
        public readonly int X = x, Y = y;
        public ulong Parts;
        public readonly Box Bounds => new(X,Y,X,Y);
    }

    private sealed class Way(Box bounds,int first,int count,int modes)
    {
        public readonly Box Bounds = bounds;
        public readonly int First = first, Count = count, Modes = modes;
        public ulong Parts;
    }

    private sealed class Part(Box selection)
    {
        public readonly Box Area = selection;
        public Box Actual = Box.Empty;
        public int Modes, Nodes, Ways, Relations, Roads;
        public string Name;
        public bool Ready => Modes == Profiles.All && Actual.Fits(Width);
    }

    private readonly Dictionary<long,Node> nodes = new();
    private readonly Dictionary<long,Way> ways = new();
    private readonly List<long> refs = new();
    private readonly List<OsmRelation> relations = new();
    private readonly Dictionary<long,ulong> members = new();
    private readonly List<Part> parts = new();
    private readonly List<Box> roads = new();
    private readonly List<string> rejected = new();
    private int broken, incompleteRoads, unprojectable;

    private static int E7(double x) => checked((int)Math.Round(x*U));

    private void Read(string file)
    {
        Osm.Read(file, locations:false, untaggedNodes:true,
            node: n => nodes.Add(n.Id,new(E7(n.Lon),E7(n.Lat))),
            relation: relations.Add,
            way: w =>
            {
                var span = Box.Empty;
                var (a,b) = Profiles.Directions(w.Tags);
                int modes = a|b;
                foreach (var p in w.Nodes)
                {
                    if (!nodes.TryGetValue(p.Id,out var n))
                    {
                        broken++;
                        if (modes != 0)
                        {
                            incompleteRoads++;
                            rejected.Add($"{w.Id}\tmissing-node\t\t");
                        }
                        return;
                    }
                    span = span.Add(n.Bounds);
                }
                if (w.Nodes.Length < 2)
                {
                    if (modes != 0) { incompleteRoads++; rejected.Add($"{w.Id}\tdegenerate\t\t"); }
                    broken++;
                    return;
                }
                if (!span.Fits(Width))
                {
                    unprojectable++;
                    if (modes != 0) rejected.Add($"{w.Id}\tprojection\t{span.Lat:F7}\t{span.Lon:F7}");
                    return;
                }
                if (modes != 0) roads.Add(span);
                ways.Add(w.Id,new(span,refs.Count,w.Nodes.Length,modes));
                foreach (var p in w.Nodes) refs.Add(p.Id);
            });
        Console.WriteLine($"{nodes.Count} nodes, {ways.Count} complete ways, {relations.Count} relations, {roads.Count} routable ways");
        Console.WriteLine($"Missing references or degenerate: {broken} ({incompleteRoads} roads), outside projection: {unprojectable}");
    }

    // Divide the longer projected axis. Using whole road bounds for every child
    // avoids gaps at the cut. Unrelated distant coastlines do not move the cut.
    private static void Divide(List<Box> list, double limit, List<Box> result)
    {
        if (list.Count == 0) return;
        var box = list.Aggregate(Box.Empty,(b,x) => b.Add(x));
        if (box.Fits(limit) || list.Count == 1) { result.Add(box); return; }
        bool splitX = box.X > box.Y || (long)box.E-box.W > 180*U;
        var first = new List<Box>();
        var second = new List<Box>();
        foreach (var b in list)
            ((splitX ? b.Lon < box.Lon : b.Lat < box.Lat) ? first : second).Add(b);
        if (first.Count == 0 || second.Count == 0)
        {
            first = list.GetRange(0,list.Count/2);
            second = list.GetRange(first.Count,list.Count-first.Count);
        }
        Divide(first,limit,result);
        Divide(second,limit,result);
    }

    private void Plan(List<Box> windows, double limit, double padding)
    {
        if (windows.Count == 0)
        {
            Divide(roads,limit,windows);
            // Merge sparse neighbouring leaves where a whole atlas suffices.
            for (int i = 0; i < windows.Count; i++)
                for (int j = windows.Count-1; j > i; j--)
                {
                    var both = windows[i].Add(windows[j]);
                    if (!both.Fits(limit)) continue;
                    windows[i] = both;
                    windows.RemoveAt(j);
                }
            for (int i=0; i<windows.Count; i++) windows[i] = windows[i].Pad(padding);
        }
        if (windows.Count is 0 or > 64)
            throw new InvalidDataException("Нет доступных дорог или требуется больше 64 частей. Задайте --box.");
        parts.AddRange(windows.Select(b => new Part(b)));
        // First reserve all in-window nodes, then expand only for complete ways.
        foreach (long id in nodes.Keys)
        {
            ref var n = ref CollectionsMarshal.GetValueRefOrNullRef(nodes,id);
            for (int i=0; i<parts.Count; i++)
            {
                var p = parts[i];
                if (!p.Area.Contains(n.X,n.Y)) continue;
                n.Parts |= 1UL << i;
                p.Actual = p.Actual.Add(n.Bounds);
            }
        }
        foreach (var w in ways.Values)
            for (int i=0; i<parts.Count; i++)
                if (w.Bounds.Hits(parts[i].Area)) Include(i,w);
    }

    private void Include(int i, Way w)
    {
        ulong bit = 1UL << i;
        if ((w.Parts & bit) != 0) return;
        var p = parts[i];
        var b = p.Actual.Add(w.Bounds);
        if (!b.Fits(Width)) return;
        p.Actual = b;
        p.Modes |= w.Modes;
        if (w.Modes != 0) p.Roads++;
        w.Parts |= bit;
        p.Ways++;
        for (int j=w.First; j<w.First+w.Count; j++)
            CollectionsMarshal.GetValueRefOrNullRef(nodes,refs[j]).Parts |= bit;
    }

    private ulong Common(OsmRelation r)
    {
        if (r.Members.Length == 0) return 0;
        ulong mask = ulong.MaxValue;
        foreach (var m in r.Members)
        {
            mask &= m.Type switch
            {
                'w' => ways.GetValueOrDefault(m.Id)?.Parts ?? 0,
                'n' => nodes.GetValueOrDefault(m.Id).Parts,
                _ => members.GetValueOrDefault(m.Id)
            };
            if (mask == 0) break;
        }
        return mask;
    }

    private void Relations()
    {
        // Include missing members of rendered areas and turn restrictions
        // crossing the cut. Never emit a relation containing a dangling ID.
        foreach (var r in relations)
        {
            string type = r.Tags.GetValueOrDefault("type");
            if (type != "restriction" && !(type is "multipolygon" or "boundary" &&
                (r.Tags.ContainsKey("place") || r.Tags.ContainsKey("addr:housenumber") ||
                 Profiles.AreaClass(r.Tags) != null))) continue;
            Box bounds = Box.Empty;
            ulong mask = 0;
            foreach (var m in r.Members)
            {
                if (m.Type == 'w' && ways.TryGetValue(m.Id,out var w))
                {
                    mask |= w.Parts;
                    bounds = bounds.Add(w.Bounds);
                }
                else if (m.Type == 'n' && nodes.TryGetValue(m.Id,out var n)) bounds = bounds.Add(n.Bounds);
                else { mask = 0; break; }
            }
            for (; mask != 0; mask &= mask-1)
            {
                int i = BitOperations.TrailingZeroCount(mask);
                var p = parts[i];
                var extended = p.Actual.Add(bounds);
                if (!extended.Fits(Width)) continue;
                p.Actual = extended;
                foreach (var m in r.Members)
                    if (m.Type == 'w') Include(i,ways[m.Id]);
                    else CollectionsMarshal.GetValueRefOrNullRef(nodes,m.Id).Parts |= 1UL << i;
            }
        }
        // Resolve nested relations in dependency order, dropping incomplete cycles.
        bool changed;
        var nested = new List<OsmRelation>();
        foreach (var r in relations)
            if (r.Members.Any(m => m.Type == 'r')) nested.Add(r);
            else members.Add(r.Id,Common(r));
        do
        {
            changed = false;
            foreach (var r in nested)
            {
                if (members.ContainsKey(r.Id)) continue;
                ulong mask = Common(r);
                if (mask == 0) continue;
                members.Add(r.Id,mask);
                changed = true;
            }
        } while (changed);
        foreach (var n in nodes.Values)
            for (ulong mask=n.Parts; mask != 0; mask &= mask-1)
                parts[BitOperations.TrailingZeroCount(mask)].Nodes++;
        foreach (var m in members.Values)
            for (ulong mask=m; mask != 0; mask &= mask-1)
                parts[BitOperations.TrailingZeroCount(mask)].Relations++;
    }

    private void Write(string file, string dest, bool plan)
    {
        string prefix = Path.GetFileNameWithoutExtension(file);
        if (prefix.EndsWith(".osm",StringComparison.OrdinalIgnoreCase)) prefix = prefix[..^4];
        string time = Osm.Header(file).Timestamp;
        ulong active = 0;
        var lines = new List<string> { "file\tstatus\tlat\tlon\twidth_km\theight_km\twest\tsouth\teast\tnorth\tnodes\tways\trelations\troads\tmodes" };
        var names = new HashSet<string>();
        for (int i=0;i<parts.Count;i++)
        {
            var p = parts[i];
            var b = p.Actual.Valid ? p.Actual : p.Area;
            p.Name = $"{prefix}_{p.Area.Code}.osm.pbf";
            for (int n=2; !names.Add(p.Name); n++) p.Name = $"{prefix}_{p.Area.Code}_{n}.osm.pbf";
            string status = !p.Actual.Valid ? "empty" : !p.Actual.Fits(Width) ? "oversize" : !p.Ready ? "no-profile" : "ready";
            if (p.Ready) active |= 1UL << i;
            string row = $"{p.Name}\t{status}\t{b.Lat:F8}\t{b.Lon:F8}\t{b.X:F2}\t{b.Y:F2}\t{b.W/U:F7}\t{b.S/U:F7}\t{b.E/U:F7}\t{b.N/U:F7}\t{p.Nodes}\t{p.Ways}\t{p.Relations}\t{p.Roads}\t{p.Modes}";
            lines.Add(row);
            Console.WriteLine(row);
        }
        int omitted = ways.Values.Count(w => (w.Parts & active) == 0 && w.Modes != 0);
        Console.WriteLine($"Outside ready parts: {ways.Values.Count(w => (w.Parts & active) == 0)} ways including {omitted} routable ways");
        if (plan) return;
        Directory.CreateDirectory(dest);
        string Temporary(Part p) => Path.Combine(dest,p.Name+".partial");
        var outputs = new PbfWriter[parts.Count];
        try
        {
            foreach (var (i,p) in parts.Index())
                if (p.Ready) outputs[i] = new(Temporary(p),p.Actual.Header(time));
            if (active != 0) Osm.Read(file, locations:false, untaggedNodes:true, node: n =>
            {
                for (ulong mask = nodes[n.Id].Parts & active; mask != 0; mask &= mask-1)
                    outputs[BitOperations.TrailingZeroCount(mask)].Node(n);
            }, way: w =>
            {
                if (!ways.TryGetValue(w.Id,out var e)) return;
                for (ulong mask=e.Parts & active; mask != 0; mask &= mask-1)
                    outputs[BitOperations.TrailingZeroCount(mask)].Way(w);
            }, relation: r =>
            {
                for (ulong mask=members.GetValueOrDefault(r.Id) & active; mask != 0; mask &= mask-1)
                    outputs[BitOperations.TrailingZeroCount(mask)].Relation(r);
            });
        }
        finally { foreach (var writer in outputs) writer?.Dispose(); }
        foreach (var p in parts)
            if (p.Ready) File.Move(Temporary(p),Path.Combine(dest,p.Name));
        if (omitted != 0 || rejected.Count != 0)
        {
            using var report = new StreamWriter(Path.Combine(dest,"excluded-roads.tsv"));
            report.WriteLine("way\treason\tlat\tlon");
            foreach (var row in rejected) report.WriteLine(row);
            foreach (var (id,w) in ways)
                if (w.Modes != 0 && (w.Parts & active) == 0)
                    report.WriteLine($"{id}\toutside\t{w.Bounds.Lat:F7}\t{w.Bounds.Lon:F7}");
        }
        File.WriteAllLines(Path.Combine(dest,"report.tsv"),lines);
        if (active == 0) throw new InvalidDataException("Нет фрагментов, подходящих для экспорта. См. report.tsv.");
    }

    // Called with a private snapshot in the export worker. Keep the report and
    // actual file names together rather than reconstructing part names from centres.
    internal static string[] ForExport(string source, string destination, double limit, bool reduce = false)
    {
        var job = new Split();
        job.Read(source);
        // A long administrative boundary can keep the file extent unchanged
        // across cuts. For a memory limit retry, shrink the road extent itself.
        if (reduce && job.roads.Count != 0)
        {
            var box = job.roads.Aggregate(Box.Empty, (b,x) => b.Add(x));
            limit = Math.Min(limit, Math.Max(box.X,box.Y)*.55);
        }
        job.Plan([], limit, Math.Min(20, limit * .05));
        job.Relations();
        if (job.parts.Any(p => !p.Ready))
            throw new InvalidDataException("Не во всех частях карты есть дороги для трёх режимов. Выберите другой набор регионов.");
        job.Write(source, destination, false);
        if (File.Exists(Path.Combine(destination, "excluded-roads.tsv")))
            Console.WriteLine("WARNING В исходном файле есть неполные дороги или дороги вне проекции.");
        return job.parts.Select(p => Path.Combine(destination, p.Name)).ToArray();
    }

    public static void Run(string[] args)
    {
        const string help = "split INPUT.osm.pbf OUTPUT_FOLDER [--plan] [--max-km 1560] [--overlap-km 20] [--box W S E N ...]";
        if (args.Length < 2) throw new ArgumentException(help);
        var windows = new List<Box>();
        double limit = 1560, padding = 20;
        bool plan = false;
        for (int i=2;i<args.Length;i++)
        {
            double Number() => ++i < args.Length && double.TryParse(args[i],out var n) && double.IsFinite(n)
                ? n : throw new ArgumentException(help);
            switch (args[i])
            {
                case "--plan": plan = true; break;
                case "--max-km": limit = Number(); break;
                case "--overlap-km": padding = Number(); break;
                case "--box":
                    var box = new Box(E7(Number()),E7(Number()),E7(Number()),E7(Number()));
                    if (box.W < -180*U || box.E > 180*U || box.S < -90*U || box.N > 90*U || !box.Fits(Width))
                        throw new ArgumentException("Окно должно помещаться в WLD1 без пересечения 180°.");
                    windows.Add(box);
                    break;
                default: throw new ArgumentException(help);
            }
        }
        if (limit is <= 0 or > Width || padding is < 0 or > Width/2) throw new ArgumentException(help);
        if (!args[0].EndsWith(".pbf", StringComparison.OrdinalIgnoreCase)) throw new ArgumentException(help);
        if (!plan && (File.Exists(args[1]) || Directory.Exists(args[1]) && Directory.EnumerateFileSystemEntries(args[1]).Any()))
            throw new IOException("Папка для фрагментов должна быть пустой.");
        // Keep both passes on the same local snapshot.
        using var snapshot = File.Open(args[0], FileMode.Open, FileAccess.Read, FileShare.Read);
        var job = new Split();
        job.Read(args[0]);
        job.Plan(windows,limit,padding);
        job.Relations();
        job.Write(args[0],args[1],plan);
    }
}
