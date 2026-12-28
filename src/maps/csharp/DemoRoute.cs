using System.Runtime.InteropServices;

namespace Maps;

internal static class DemoRoute
{
    [StructLayout(LayoutKind.Sequential, Pack = 1)]
    private readonly record struct Node(int X, int Y, int First);
    [StructLayout(LayoutKind.Sequential, Pack = 1)]
    private readonly record struct Edge(int To, ushort Dm, byte Modes, byte Kind);

    // Probe the same candidate points against the actual compressed graph as on the PSP.
    public static List<int[]> Candidates(Projection projection, double[] demo)
    {
        using var file = new BinaryReader(File.OpenRead("raw.bin"));
        int n = file.ReadInt32(), m = file.ReadInt32();
        file.ReadInt32(); // restrictions follow the edges
        var nodes = new Node[n + 1];
        var edges = new Edge[m];
        file.BaseStream.ReadExactly(MemoryMarshal.AsBytes(nodes.AsSpan()));
        file.BaseStream.ReadExactly(MemoryMarshal.AsBytes(edges.AsSpan()));
        int modes = 0, count = 0;
        foreach (var e in edges)
        {
            modes |= e.Modes;
            if (e.Modes == 7 && e.Kind >= 2) count++;
        }
        if ((modes & 7) != 7) throw new InvalidDataException("Для сборки нужны доступные дороги для автомобиля, пешехода и велосипеда.");
        if (demo != null)
        {
            var route = Descriptors.Demo(projection, demo);
            if (route.Any(c => c is < -Graph.WideHalf or >= Graph.WideHalf))
                throw new ArgumentException("Демонстрационные точки выходят за пределы карты.");
            return [route];
        }

        // Prefer dense neighbourhoods with all three profiles over motorway junctions.
        var choices = new List<int>();
        var cells = new Dictionary<int, (long X, long Y, int N)>();
        for (int i = 0; i < edges.Length; i++)
        {
            var e = edges[i];
            if (count < 10 ? (e.Modes & 1) == 0 : e.Modes != 7 || e.Kind < 2) continue;
            choices.Add(i);
            var p = nodes[e.To];
            int cell = (int)Math.Floor(p.X / 2000d) * 1024 + (int)Math.Floor(p.Y / 2000d);
            var c = cells.GetValueOrDefault(cell);
            cells[cell] = (c.X + p.X, c.Y + p.Y, c.N + 1);
        }
        var result = new List<int[]>();
        var seen = new HashSet<(int,int,int,int)>();
        void Add(Node a, Node b)
        {
            if (seen.Add((a.X, a.Y, b.X, b.Y))) result.Add([a.X, a.Y, b.X, b.Y]);
        }
        foreach (var entry in cells.OrderByDescending(c => c.Value.N).ThenByDescending(c => c.Key).Take(4))
        {
            var c = entry.Value;
            double cx = (double)c.X / c.N, cy = (double)c.Y / c.N;
            var nearby = choices.Select(i => nodes[edges[i].To])
                                .Where(p => Math.Abs(p.X-cx) < 4000 && Math.Abs(p.Y-cy) < 4000).ToArray();
            Node Nearest(double x, double y) => nearby.MinBy(p => (p.X-x)*(p.X-x) + (p.Y-y)*(p.Y-y));
            foreach (int d in new[] {1350, 650, 200})
                foreach (var (x,y) in new[] {(d,0),(0,d),(d,-d)})
                {
                    var a = Nearest(cx-x, cy-y);
                    var b = Nearest(cx+x, cy+y);
                    if (a.X == b.X && a.Y == b.Y) continue;
                    Add(a,b);
                    Add(b,a);
                }
        }
        int samples = Math.Min(choices.Count, 24), from = 0;
        for (int j = 0; j < samples; j++)
        {
            int edge = choices[(int)((long)j * (choices.Count - 1) / Math.Max(1, samples - 1))];
            while (nodes[from + 1].First <= edge) from++;
            Add(nodes[from], nodes[edges[edge].To]);
        }
        return result;
    }
}
