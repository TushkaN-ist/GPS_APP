using System.IO.Compression;
using System.Text.Json;

namespace Maps;

// Legacy single-city GPS1 atlas. Render a bounded block at 2x, then average
// each 2x2 group into the same indexed palette on every level.
internal static class Tiles
{
    private const int Tile = 256, Block = 1024, Side = 2 * Block;
    private const int HalfW = CityExtract.HalfW, HalfH = CityExtract.HalfH;
    private static readonly int[,] Widths = {
        {1,4,7,9,11,12}, {1,3,5,6,8,9}, {1,2,3,5,6,7}, {0,1,2,3,4,5},
        {0,0,1,2,3,4}, {0,0,1,1,2,3}, {0,0,0,1,2,2}, {0,0,0,1,1,1}
    };
    private static readonly byte[] Roads = [5,6,6,7,8,9];
    private const byte Casing = 10, Ink = 11, Halo = 12;
    private static readonly int[] Base = [0xf2efe9,0xe6e4e6,0xbadfc1,0x97d4eb,0xd7d1c9,
        0xc5b39f,0xffffff,0xfffdf5,0xffdc91,0xffca76,0xcdc9c2,0x526170,0xfffefa];

    private static (byte[] Rgba, byte[] Mix) Palette()
    {
        static int R(int c) => c >> 16;
        static int G(int c) => c >> 8 & 255;
        static int B(int c) => c & 255;
        var colors = new List<int>(Base);
        for (int i = 0; i < Base.Length; i++)
            for (int j = 0; j < i; j++)
                for (int n = 1; n <= 3; n++)
                {
                    int Blend(int a, int b) => (a * n + b * (4 - n)) / 4;
                    int a = Base[i], b = Base[j];
                    colors.Add(Blend(R(a),R(b)) << 16 | Blend(G(a),G(b)) << 8 | Blend(B(a),B(b)));
                }
        var rgba = new byte[1024];
        for (int i = 0; i < 256; i++)
        {
            int c = colors[i < colors.Count ? i : 0];
            rgba[i*4] = (byte)R(c);
            rgba[i*4+1] = (byte)G(c);
            rgba[i*4+2] = (byte)B(c);
            rgba[i*4+3] = 255;
        }

        // Four 4-bit ink indices form the key. Compute nearest shades once, not per pixel.
        var mix = new byte[65536];
        for (int p = 0; p < Base.Length; p++)
        for (int q = 0; q < Base.Length; q++)
        for (int u = 0; u < Base.Length; u++)
        for (int v = 0; v < Base.Length; v++)
        {
            int key = p | q << 4 | u << 8 | v << 12;
            int r = (R(Base[p]) + R(Base[q]) + R(Base[u]) + R(Base[v]) + 2) / 4;
            int g = (G(Base[p]) + G(Base[q]) + G(Base[u]) + G(Base[v]) + 2) / 4;
            int b = (B(Base[p]) + B(Base[q]) + B(Base[u]) + B(Base[v]) + 2) / 4;
            int best = int.MaxValue;
            for (int i = 0; i < colors.Count; i++)
            {
                int c = colors[i], x = r - R(c), y = g - G(c), z = b - B(c);
                int distance = x*x + y*y + z*z;
                if (distance < best) { mix[key] = (byte)i; best = distance; }
                if (best == 0) break;
            }
        }
        return (rgba, mix);
    }

    private readonly record struct Pt(int X, int Y);
    private sealed record Area(byte Kind, Pt[][] Rings);
    private sealed record Road(int Kind, string Name, Pt[] Points);
    private sealed record Caption(int Left, int Top, int Width, int Height, byte[] Pixels);
    private sealed class Work
    {
        public readonly List<Area> Areas = [];
        public readonly List<Road> Roads = [];
        public readonly List<Caption> Captions = [];
    }

    private sealed class Data
    {
        public readonly List<Area> Areas = [];
        public readonly List<Road> Roads = [];
        public readonly List<(string Name, Pt Position)> Places = [];

        public Data(string path)
        {
            static Pt Point(JsonElement p) => new(p[0].GetInt32(), p[1].GetInt32());
            static Pt[] Ring(JsonElement r) => r.EnumerateArray().Select(Point).ToArray();
            using var input = File.OpenRead(path);
            using var doc = JsonDocument.Parse(input);
            var root = doc.RootElement;
            foreach (var a in root.GetProperty("areas").EnumerateArray())
            {
                byte kind = a[0].GetString() switch {
                    "industrial" => 1, "green" => 2, "water" => 3, "block" => 4,
                    _ => throw new InvalidDataException("Unknown surface layer")
                };
                Areas.Add(new(kind, a[1].EnumerateArray().Select(Ring).ToArray()));
            }
            foreach (var r in root.GetProperty("roads").EnumerateArray())
                Roads.Add(new(r[0].GetInt32(), r[1].GetString(), Ring(r[2])));
            foreach (var p in root.GetProperty("places").EnumerateArray())
                Places.Add((p[0].GetString(), Point(p[1])));
        }
    }

    // Use the existing Onest bitmaps at 19 px, enlarged to 22 px before rotation.
    private sealed class Font
    {
        private readonly record struct Glyph(int Advance, int Width, int Height, int Left, int Top, byte[] Pixels);
        private readonly Dictionary<char, Glyph> glyphs = new();
        public Font()
        {
            string basic = new(Enumerable.Range(32,95).Concat(Enumerable.Range(1040,64)).Select(i => (char)i).ToArray());
            Read("assets/font.bin", basic + "Ёё©°");
            Read("assets/font_ui.bin", null);
        }

        private void Read(string path, string alphabet)
        {
            using var f = new BinaryReader(File.OpenRead(path));
            if (alphabet == null)
            {
                int count = f.ReadUInt16();
                alphabet = new string(Enumerable.Range(0,count).Select(_ => (char)f.ReadUInt16()).ToArray());
            }
            long start = f.BaseStream.Position + 4 * alphabet.Length * 9;
            f.BaseStream.Position += 3 * alphabet.Length * 9;
            foreach (char c in alphabet)
            {
                int offset = f.ReadInt32(), advance = f.ReadByte(), w = f.ReadByte(), h = f.ReadByte();
                int left = f.ReadSByte(), top = f.ReadSByte();
                long next = f.BaseStream.Position;
                f.BaseStream.Position = start + offset;
                glyphs[c] = new(advance, w, h, left, top, f.ReadBytes(w*h));
                f.BaseStream.Position = next;
            }
        }

        public Caption Label(string text, int x, int y, double angle)
        {
            string name = text.Replace("улица ", "ул. ").Replace(" улица", " ул.").Replace("проспект", "пр-т");
            var letters = name.Select(c => glyphs.GetValueOrDefault(c, glyphs['?'])).ToArray();
            int w = letters.Sum(g => g.Advance) + 10, top = letters.Min(g => g.Top);
            int h = letters.Max(g => g.Top + g.Height) - top + 10;
            var raw = new byte[w*h];
            int pen = 5;
            foreach (var g in letters)
            {
                for (int j = 0; j < g.Height; j++)
                    for (int i = 0; i < g.Width; i++)
                        if (g.Pixels[j*g.Width+i] >= 100)
                        {
                            int pos = (5 + g.Top - top + j) * w + pen + g.Left + i;
                            raw[pos] = Ink;
                            for (int dy = -3; dy <= 3; dy++)
                                for (int dx = -3; dx <= 3; dx++)
                                    if (dy*dy + dx*dx <= 9 && raw[pos+dx+dy*w] == 0) raw[pos+dx+dy*w] = Halo;
                        }
                pen += g.Advance;
            }
            const double scale = 22.0 / 19;
            double c = Math.Cos(angle), s = Math.Sin(angle);
            int width = (int)Math.Ceiling((w * Math.Abs(c) + h * Math.Abs(s)) * scale);
            int height = (int)Math.Ceiling((w * Math.Abs(s) + h * Math.Abs(c)) * scale);
            var pixels = new byte[width*height];
            for (int j = 0; j < height; j++)
                for (int i = 0; i < width; i++)
                {
                    double dx = (i + 0.5 - width * 0.5) / scale, dy = (j + 0.5 - height * 0.5) / scale;
                    int a = (int)Math.Floor(dx*c + dy*s + w*0.5), b = (int)Math.Floor(dy*c - dx*s + h*0.5);
                    if ((uint)a < w && (uint)b < h) pixels[j*width+i] = raw[b*w+a];
                }
            return new(x - width/4, y - height/4, width, height, pixels);
        }
    }

    private static IEnumerable<Caption> Labels(Data data, Font font, int level)
    {
        int scale = 1 << level;
        var choices = new List<(int Kind, double Length, string Name, double X, double Y, double Angle)>();
        if (level >= 5)
            foreach (var (name, p) in data.Places)
                if (!string.IsNullOrEmpty(name) && name.Length <= 160) choices.Add((7, 0, name, p.X, p.Y, 0));
        foreach (var (kind, name, points) in data.Roads)
        {
            if (string.IsNullOrEmpty(name) || name.Length > 48 || kind < Math.Max(1,level-1)) continue;
            var a = points[0]; var b = points[^1];
            double dx = b.X - a.X, dy = b.Y - a.Y;
            double length = Math.Sqrt(dx*dx + dy*dy) / scale;
            if (length < Math.Max(34, 2 * name.Length) || (kind < 3 && length < 85)) continue;
            double angle = Math.Atan2(dy, dx);
            if (angle > Math.PI/2) angle -= Math.PI;
            if (angle < -Math.PI/2) angle += Math.PI;
            var mid = points[points.Length/2];
            choices.Add((kind, length, name, points.Length >= 5 ? mid.X : (a.X+b.X)*0.5,
                points.Length >= 5 ? mid.Y : (a.Y+b.Y)*0.5, angle));
        }
        var grid = new HashSet<Pt>();
        var seen = new Dictionary<string, List<Pt>>();
        foreach (var item in choices.OrderByDescending(c => c.Kind).ThenByDescending(c => c.Length)
            .ThenByDescending(c => c.Name, StringComparer.Ordinal).ThenByDescending(c => c.X)
            .ThenByDescending(c => c.Y).ThenByDescending(c => c.Angle))
        {
            int x = (int)Math.Round((item.X + HalfW) / scale), y = (int)Math.Round((item.Y + HalfH) / scale);
            if (grid.Contains(new(x / 20, y / 20))) continue;
            if (!seen.TryGetValue(item.Name, out var positions)) seen[item.Name] = positions = [];
            if (positions.Any(p => (long)(p.X-x)*(p.X-x) + (long)(p.Y-y)*(p.Y-y) < 62500)) continue;
            var label = font.Label(item.Name, x, y, item.Angle);
            var cells = new List<Pt>();
            for (int i = (label.Left-2)/20; i <= (label.Left+label.Width/2+2)/20; i++)
                for (int j = (label.Top-2)/20; j <= (label.Top+label.Height/2+2)/20; j++) cells.Add(new(i,j));
            if (grid.Overlaps(cells)) continue;
            positions.Add(new(x,y));
            grid.UnionWith(cells);
            yield return label;
        }
    }

    private sealed class Canvas(int x0, int y0)
    {
        private readonly byte[] pixels = new byte[Side * Side];
        private readonly List<int>[] crossings = new List<int>[Side];

        public void Polygon(Pt[] points, byte color)
        {
            if (points.Length < 3) return;
            int lo = Side, hi = 0;
            Pt a = points[^1];
            foreach (var b in points)
            {
                int first = Math.Max(0, Math.Min(a.Y, b.Y) - y0);
                int last = Math.Min(Side, Math.Max(a.Y, b.Y) - y0);
                if (first < last)
                {
                    lo = Math.Min(lo, first);
                    hi = Math.Max(hi, last);
                    double slope = (double)(b.X-a.X) / (b.Y-a.Y);
                    for (int j = first; j < last; j++)
                        (crossings[j] ??= []).Add((int)Math.Round(a.X - x0 + (j + y0 + 0.5 - a.Y) * slope));
                }
                a = b;
            }
            for (int j = lo; j < hi; j++)
            {
                var row = crossings[j];
                if (row == null) continue;
                row.Sort();
                for (int i = 1; i < row.Count; i += 2)
                {
                    int start = Math.Max(0, row[i-1]), end = Math.Min(Side, row[i]);
                    if (end > start) pixels.AsSpan(j * Side + start, end - start).Fill(color);
                }
                row.Clear();
            }
        }

        public void Line(Pt[] points, int radius, byte color)
        {
            for (int k = 0; k < points.Length; k++)
            {
                int x = points[k].X - x0, y = points[k].Y - y0;
                // Round joins and endpoints.
                for (int j = Math.Max(-radius, -y); j < Math.Min(radius, Side-y); j++)
                {
                    int arm = (int)Math.Round(Math.Sqrt(radius*radius - (j+0.5)*(j+0.5)));
                    int start = Math.Max(0,x-arm), end = Math.Min(Side,x+arm);
                    if (end > start) pixels.AsSpan((y+j)*Side+start, end-start).Fill(color);
                }
                if (k == 0) continue;
                int a = points[k-1].X - x0, b = points[k-1].Y - y0;
                if ((a == x && b == y) || Math.Min(a,x) >= Side + radius || Math.Max(a,x) < -radius ||
                    Math.Min(b,y) >= Side + radius || Math.Max(b,y) < -radius) continue;
                bool flip = Math.Abs(y-b) > Math.Abs(x-a);
                if (flip) { (a,b) = (b,a); (x,y) = (y,x); }
                if (a > x) { (a,x) = (x,a); (b,y) = (y,b); }
                double slope = (double)(y-b)/(x-a), thickness = radius * Math.Sqrt(1 + slope*slope);
                for (int i = Math.Max(0, a); i < Math.Min(Side,x); i++)
                {
                    double center = b + (i+0.5-a)*slope;
                    int first = Math.Max(0,(int)Math.Round(center-thickness)), last = Math.Min(Side,(int)Math.Round(center+thickness));
                    for (int j = first; j < last; j++) pixels[flip ? i*Side+j : j*Side+i] = color;
                }
            }
        }

        public void Paste(Caption image)
        {
            int left = image.Left * 2 - x0, top = image.Top * 2 - y0;
            for (int j = Math.Max(0,-top); j < Math.Min(image.Height,Side-top); j++)
                for (int i = Math.Max(0,-left); i < Math.Min(image.Width,Side-left); i++)
                {
                    byte value = image.Pixels[j*image.Width+i];
                    if (value != 0) pixels[(top+j)*Side+left+i] = value;
                }
        }

        public void Reduce(int x, int y, byte[] output, byte[] mix)
        {
            for (int j = 0; j < Tile; j++)
            {
                int start = 2 * ((y+j) * Side + x);
                for (int i = 0; i < Tile; i++)
                {
                    int p = start + i*2;
                    output[j*Tile+i] = mix[pixels[p] | pixels[p+1] << 4 | pixels[p+Side] << 8 | pixels[p+Side+1] << 12];
                }
            }
        }
    }

    private static byte[] Compress(byte[] tile)
    {
        using var buffer = new MemoryStream();
        using (var zip = new ZLibStream(buffer, new ZLibCompressionOptions { CompressionLevel = 4 }, true)) zip.Write(tile);
        return buffer.ToArray();
    }

    private static byte[][] Render(Data data, Font font, int level, byte[] mix)
    {
        int scale = 1 << level;
        int w = (HalfW * 2 / scale + Tile - 1) / Tile * Tile;
        int h = (HalfH * 2 / scale + Tile - 1) / Tile * Tile;
        var blocks = new Dictionary<Pt, Work>();

        IEnumerable<Work> Blocks(int x, int y, int r, int b)
        {
            if (r < 0 || b < 0) yield break;
            for (int j = Math.Max(0, y / Block); j <= Math.Min(h-1,b) / Block; j++)
                for (int i = Math.Max(0, x / Block); i <= Math.Min(w-1,r) / Block; i++)
                {
                    var key = new Pt(i*Block,j*Block);
                    if (!blocks.TryGetValue(key, out var work)) blocks[key] = work = new();
                    yield return work;
                }
        }
        Pt[] Project(Pt[] pts) => pts.Select(p => new Pt((int)Math.Round((p.X+HalfW)*2.0/scale),
            (int)Math.Round((p.Y+HalfH)*2.0/scale))).ToArray();
        IEnumerable<Work> Bounds(Pt[] pts, int pad)
        {
            int x = pts.Min(p => p.X) >> 1, y = pts.Min(p => p.Y) >> 1;
            int r = pts.Max(p => p.X) >> 1, b = pts.Max(p => p.Y) >> 1;
            if (pad == 0 && (r-x < 2 || b-y < 2)) return [];
            return Blocks(x-pad,y-pad,r+pad,b+pad);
        }

        foreach (var a in data.Areas.OrderBy(a => a.Kind))
        {
            if (level > 3 && a.Kind == 4) continue;
            var projected = new Area(a.Kind, a.Rings.Select(Project).ToArray());
            foreach (var work in Bounds(projected.Rings[0],0)) work.Areas.Add(projected);
        }
        foreach (var r in data.Roads.OrderBy(r => r.Kind))
        {
            if (Widths[level,r.Kind] == 0) continue;
            var road = new Road(r.Kind, r.Name, Project(r.Points));
            foreach (var work in Bounds(road.Points,12)) work.Roads.Add(road);
        }
        foreach (var label in Labels(data, font, level))
            foreach (var work in Blocks(label.Left,label.Top,label.Left+label.Width/2,label.Top+label.Height/2))
                work.Captions.Add(label);

        var tiles = new byte[w/Tile * (h/Tile)][];
        Array.Fill(tiles, Compress(new byte[Tile*Tile]));
        Parallel.ForEach(blocks, new ParallelOptions { MaxDegreeOfParallelism = 4 }, pair =>
        {
            var (point, work) = pair;
            var canvas = new Canvas(point.X * 2, point.Y * 2);
            foreach (var a in work.Areas)
                for (int i = 0; i < a.Rings.Length; i++) canvas.Polygon(a.Rings[i], i == 0 ? a.Kind : (byte)0);
            foreach (var road in work.Roads)
                if (road.Kind >= 2) canvas.Line(road.Points, Widths[level,road.Kind]+1, Casing);
            foreach (var road in work.Roads) canvas.Line(road.Points, Widths[level,road.Kind], Roads[road.Kind]);
            foreach (var label in work.Captions) canvas.Paste(label);
            var tile = new byte[Tile*Tile];
            for (int y = point.Y; y < Math.Min(h, point.Y + Block); y += Tile)
                for (int x = point.X; x < Math.Min(w, point.X + Block); x += Tile)
                {
                    canvas.Reduce(x-point.X,y-point.Y,tile,mix);
                    tiles[y/Tile * (w/Tile) + x/Tile] = Compress(tile);
                }
        });
        return tiles;
    }

    internal static void Run(string[] args)
    {
        string input = "build", output = "build/city";
        for (int i = 0; i < args.Length; i += 2)
        {
            if (i + 1 == args.Length) throw new ArgumentException("Missing option value " + args[i]);
            switch (args[i])
            {
                case "--input": input = args[i+1]; break;
                case "--out": output = args[i+1]; break;
                default: throw new ArgumentException("Invalid argument " + args[i]);
            }
        }
        Directory.CreateDirectory(output);
        var data = new Data(Path.Combine(input, "geometry.json"));
        var font = new Font();
        var (rgba, mix) = Palette();
        var tiles = new List<byte[]>();
        for (int level = 0; level < Widths.GetLength(0); level++)
        {
            tiles.AddRange(Render(data, font, level, mix));
            Console.WriteLine($"{1 << level} m/px complete, {tiles.Count} tiles so far");
        }
        string temp = Path.Combine(output, $"map.{Guid.NewGuid():N}.tmp");
        try
        {
            using (var f = new BinaryWriter(File.Open(temp, FileMode.CreateNew, FileAccess.Write)))
            {
                f.Write(File.ReadAllBytes(Path.Combine(input, "graph.bin")));
                f.Write(rgba);
                int offset = checked((int)f.BaseStream.Position + 4*(tiles.Count + 1));
                foreach (var tile in tiles)
                {
                    f.Write(offset);
                    offset = checked(offset + tile.Length);
                }
                f.Write(offset);
                foreach (var tile in tiles) f.Write(tile);
            }
            File.Move(temp, Path.Combine(output, "map.bin"), true);
        }
        finally { File.Delete(temp); }
        File.Copy(Path.Combine(input, "source.txt"), Path.Combine(output, "MAP-LICENSE.txt"), true);
    }
}
