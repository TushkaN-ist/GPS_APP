using System.IO.Compression;
using Pt = (int X, int Y);

namespace Maps;

// Optional visual layer for VTA2. Each 1024-unit square covers 1, 4 or 16 km.
// The three grids share the atlas origin and feed zoom levels 0..2, 3..4 and 5..6.
// This is independent of transit.bin: drawing a railway does not make it routable.
internal sealed class Tracks(Projection grid)
{
    const int Yard = 0, Underground = 1, Tram = 2, Main = 3;
    const int Side = 1024, Pad = 12;
    private readonly Dictionary<int,List<ulong>> sectors = new();

    internal void Add(OsmWay way)
    {
        var tags = way.Tags;
        if (!tags.TryGetValue("railway", out var rail) ||
            rail is not ("rail" or "narrow_gauge" or "tram" or "subway" or "light_rail" or "monorail" or "funicular") ||
            tags.GetValueOrDefault("disused") == "yes" || tags.GetValueOrDefault("abandoned") == "yes" ||
            tags.GetValueOrDefault("construction") is not (null or "no") ||
            tags.GetValueOrDefault("proposed") is not (null or "no")) return;
        int kind = tags.GetValueOrDefault("service") is "siding" or "yard" or "spur" or "crossover" ? Yard :
            rail == "subway" || tags.GetValueOrDefault("tunnel") is not (null or "no") ? Underground :
            rail is "rail" or "narrow_gauge" ? Main : Tram;
        Pt? previous = null;
        foreach (var node in way.Nodes)
        {
            if (!node.Valid) { previous = null; continue; }
            var p = grid.Project(node.Lat, node.Lon);
            Pt b = (p.X + Graph.WideHalf, p.Y + Graph.WideHalf);
            if (previous is Pt a && a != b)
            {
                for (int level = 0; level <= (kind == Main ? 2 : kind == Yard ? 0 : 1); level++)
                {
                    int shift = 2 * level;
                    int offset = (1 << shift) / 2;
                    Pt Scale(Pt v) => ((v.X + offset) >> shift, (v.Y + offset) >> shift);
                    Segment(Scale(a), Scale(b), level, kind);
                }
            }
            previous = b;
        }
    }

    private void Segment(Pt a, Pt b, int level, int kind)
    {
        if (a == b) return;
        if (a.CompareTo(b) > 0) (a,b) = (b,a);
        int limit = (2 * Graph.WideHalf) >> (10 + 2 * level);
        int left = Math.Max(0, (a.X - Pad) >> 10), right = Math.Min(limit - 1, (b.X + Pad) >> 10);
        int top = Math.Max(0, (Math.Min(a.Y,b.Y) - Pad) >> 10), bottom = Math.Min(limit - 1, (Math.Max(a.Y,b.Y) + Pad) >> 10);
        if (left > right || top > bottom) return;
        // Avoid visiting the entire bounding rectangle of a long diagonal.
        if (right-left > 2 || bottom-top > 2)
        {
            Pt mid = ((a.X+b.X)/2, (a.Y+b.Y)/2);
            Segment(a,mid,level,kind);
            Segment(mid,b,level,kind);
            return;
        }
        for (int y=top; y<=bottom; y++)
        for (int x=left; x<=right; x++)
        {
            double first=0, last=1;
            bool Clip(int value, int delta)
            {
                if (delta==0) return value >= 0 && value <= Side+2*Pad;
                double lo = -value/(double)delta, hi = (Side+2*Pad-value)/(double)delta;
                first = Math.Max(first,Math.Min(lo,hi));
                last = Math.Min(last,Math.Max(lo,hi));
                return first < last;
            }
            int sx=a.X-x*Side+Pad, sy=a.Y-y*Side+Pad, dx=b.X-a.X, dy=b.Y-a.Y;
            if (!Clip(sx,dx) || !Clip(sy,dy)) continue;
            uint Pair(double t) => (uint)Math.Round(sx+t*dx) | ((uint)Math.Round(sy+t*dy) << 16);
            uint start=Pair(first), end=Pair(last);
            if (start==end) continue;
            int key=(level<<24) | (y<<12) | x;
            if (!sectors.TryGetValue(key,out var lines)) sectors[key]=lines=[];
            lines.Add(start | ((ulong)end<<32) | ((ulong)kind<<60));
        }
    }

    internal bool Save(string path)
    {
        if (sectors.Count == 0) return false;
        string temp = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try
        {
            using (var output = new BinaryWriter(File.Create(temp)))
            {
                output.Write("TRK1"u8);
                output.Write(sectors.Count);
                output.Write(grid.Lat);
                output.Write(grid.Lon);
                output.Write(grid.Scale);
                var index = new List<(int Key,int Offset)>(sectors.Count+1);
                output.BaseStream.Position += (sectors.Count+1)*8;
                using var buffer = new MemoryStream();
                using var writer = new BinaryWriter(buffer);
                foreach (var (key,lines) in sectors.OrderBy(pair => pair.Key))
                {
                    // Sorting also keeps the main lines above sidings, and deduplicates
                    // shared tracks from adjacent or overlapping OSM extracts.
                    lines.Sort();
                    buffer.SetLength(0);
                    for (int i=0; i<lines.Count; i++)
                        if (i==0 || lines[i]!=lines[i-1]) writer.Write(lines[i]);
                    if (buffer.Length > 124*1024) throw new InvalidDataException("TRK1 sector exceeds PSP buffer");
                    index.Add((key,checked((int)output.BaseStream.Position)));
                    using var packed = new ZLibStream(output.BaseStream,CompressionLevel.Optimal,true);
                    buffer.WriteTo(packed);
                }
                index.Add((-1,checked((int)output.BaseStream.Position)));
                output.BaseStream.Position = 32;
                foreach (var item in index) { output.Write(item.Key); output.Write(item.Offset); }
            }
            File.Move(temp,path,true);
            Console.WriteLine($"TRK1 {sectors.Count} sectors, {new FileInfo(path).Length} bytes");
            return true;
        }
        finally { File.Delete(temp); }
    }
}
