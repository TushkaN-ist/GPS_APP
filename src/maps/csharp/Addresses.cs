using System.Text;
using System.Text.RegularExpressions;
using Pt = (int X, int Y);

namespace Maps;

// Both ADR formats use the same OSM spelling rules. Preserve the display text,
// folding only lookup keys and sort keys.
internal static class Addresses
{
    static readonly HashSet<string> Types = ["улица","проспект","бульвар","переулок","проезд",
        "шоссе","набережная","площадь","аллея","тракт","линия","тупик"];
    static readonly Regex Space = new(@"\s+");
    static readonly Regex Floor = new(@"(?:,\s*(?:\d+\s*ЭТАЖ|ЦОКОЛЬ)|\s+ОФ\.?\s*\d+)$");
    static readonly Regex Block = new(@"\s*(ВЛ|ЛИТ|БЛОК)\.?\s*");
    static readonly Regex Part = new(@",?\s*(?:СТР?|С|К)\.?\s*(?=\d)");
    static readonly Regex Letter = new(@"(?<=\d) (?=[А-Я])");

    public static string Clean(string text) => Space.Replace(text.Replace('«','"').Replace('»','"')
        .Replace('—','-').Replace('–','-').Normalize().Trim(), " ");

    public static string Fold(string text) => text.ToLowerInvariant().Replace('ё','е').Replace("ß","ss");

    public static string Number(string value)
    {
        string text = Clean(value).ToUpperInvariant().Replace('B','В').Replace('C','С');
        text = Floor.Replace(text, "");
        text = Block.Replace(text, m => " " + m.Groups[1].Value.ToLowerInvariant()).Trim();
        text = Part.Replace(text, m => m.Value.Contains('К') ? " к" : " с");
        if (text.Contains(',') || !text.Any(char.IsDigit)) return "";
        return Letter.Replace(text, "");
    }

    // Numeric substrings sort by value without converting long house numbers to integers.
    static int CompareNatural(string a, string b)
    {
        int i = 0, j = 0;
        while (i < a.Length && j < b.Length)
        {
            int x = i, y = j;
            while (i < a.Length && !char.IsDigit(a[i])) i++;
            while (j < b.Length && !char.IsDigit(b[j])) j++;
            int order = a.AsSpan(x, i - x).SequenceCompareTo(b.AsSpan(y, j - y));
            if (order != 0) return order;
            if (i == a.Length || j == b.Length) break;
            x = i;
            y = j;
            while (i < a.Length && char.IsDigit(a[i])) i++;
            while (j < b.Length && char.IsDigit(b[j])) j++;
            while (x < i && a[x] == '0') x++;
            while (y < j && b[y] == '0') y++;
            order = (i - x).CompareTo(j - y);
            if (order == 0) order = a.AsSpan(x, i - x).SequenceCompareTo(b.AsSpan(y, j - y));
            if (order != 0) return order;
        }
        return (a.Length - i).CompareTo(b.Length - j);
    }

    public static readonly IComparer<string> Natural = Comparer<string>.Create(CompareNatural);

    public static (string Subject, string Type) Parts(string name)
    {
        string key = Fold(name);
        int i = key.IndexOf(' ');
        if (i >= 0)
        {
            if (Types.Contains(key[..i])) return (key[(i+1)..], key[..i]);
            int j = key.LastIndexOf(' ');
            if (Types.Contains(key[(j+1)..])) return (key[..j], key[(j+1)..]);
        }
        return (key, "");
    }

    public static (string Subject, string Type, string Name) StreetKey(string name)
    {
        var (subject, type) = Parts(name);
        return (subject, type, name);
    }

    public static readonly IComparer<(string Subject, string Type, string Name)> StreetOrder =
        Comparer<(string Subject,string Type,string Name)>.Create((a,b) =>
        {
            int cmp = Natural.Compare(a.Subject, b.Subject);
            if (cmp == 0) cmp = string.CompareOrdinal(a.Type,b.Type);
            return cmp != 0 ? cmp : string.CompareOrdinal(a.Name,b.Name);
        });

    public static string Road(Dictionary<string,string> tags, bool region)
    {
        if (!tags.TryGetValue("name", out string text) || !tags.TryGetValue("highway", out string road))
            return "";
        string name = Clean(text);
        bool minor = road is "path" or "cycleway" or "service" or "footway" || (region && road == "track");
        if (name.Length == 0 || (minor && Parts(name).Type.Length == 0)) return "";
        return Profiles.Directions(tags) == (0,0) ? "" : name;
    }

    public static (long Area, Pt Point) Centroid(Pt[] ring)
    {
        long area = 0;
        Int128 x = 0, y = 0;
        for (int i = 1; i < ring.Length; i++)
        {
            var (a,b) = ring[i-1];
            var (u,v) = ring[i];
            long cross = (long)a*v - (long)b*u;
            area += cross;
            x += (Int128)(a+u)*cross;
            y += (Int128)(b+v)*cross;
        }
        if (area == 0) return (0,ring[0]);
        return (Math.Abs(area), ((int)Math.Round((double)x/(3.0*area)),(int)Math.Round((double)y/(3.0*area))));
    }

    public static Pt Middle(IReadOnlyList<Pt> points)
    {
        long sx = 0, sy = 0;
        foreach (var p in points) { sx += p.X; sy += p.Y; }
        double x = (double)sx / points.Count, y = (double)sy / points.Count;
        return points.MinBy(p => (p.X-x)*(p.X-x)+(p.Y-y)*(p.Y-y));
    }

    // A divided road can have two carriageways. Return the projection onto
    // the closest real segment, weighted by the length of all its parts.
    public static Pt StreetCenter(List<(Pt A,Pt B)> segments)
    {
        double x = 0, y = 0, total = 0;
        foreach (var (a,b) in segments)
        {
            double length = double.Hypot(a.X-b.X, a.Y-b.Y);
            total += length;
            x += (a.X+b.X)*length/2;
            y += (a.Y+b.Y)*length/2;
        }
        if (total == 0) return segments[0].A;
        x /= total;
        y /= total;
        return segments.Select(s =>
        {
            double dx = s.B.X-s.A.X, dy = s.B.Y-s.A.Y;
            double f = Math.Clamp(((x-s.A.X)*dx + (y-s.A.Y)*dy)/Math.Max(1,dx*dx+dy*dy),0,1);
            return (X:(int)Math.Round(s.A.X+f*dx),Y:(int)Math.Round(s.A.Y+f*dy));
        }).MinBy(p => (p.X-x)*(p.X-x)+(p.Y-y)*(p.Y-y));
    }

    static bool OnMap(Pt point) => point.X is >= -16384 and < 16384 && point.Y is >= -12288 and < 12288;
    internal record Street(string Name, Pt Point, List<(string Number, Pt Point)> Houses);

    // Called within one resolved street and locality. A repeated number alone
    // never identifies a destination. Only collapse identical search results
    // at the precision of the PSP grid, including overlaps between extracts.
    // The picker expects equal numbers together in a stable order.
    internal static List<(string Number, Pt Point)> HouseTargets(IEnumerable<(string Number, Pt Point,bool Building)> houses)
    {
        var targets = new Dictionary<(string Number,Pt Point),bool>();
        foreach (var (number,point,building) in houses)
        {
            var key = (number,point);
            targets[key] = building || targets.GetValueOrDefault(key);
        }
        return targets.Keys.OrderBy(h => Fold(h.Number),Natural).ThenBy(h => h.Number,StringComparer.Ordinal)
            .ThenByDescending(h => targets[h]).ThenBy(h => h.Point).ToList();
    }

    public static List<Street> Prepare(List<Pt[]> rings, List<(string Name,Pt A,Pt B)> roads,
        List<(string Name,string Number,Pt Point,bool Building)> houses, AddressBuildings buildings = null)
    {
        var boundary = new AddressBoundary(rings);
        var segments = new Dictionary<string,List<(Pt A,Pt B)>>();
        foreach (var (name,a,b) in roads)
        {
            if (!boundary.Inside(a) || !boundary.Inside(b)) continue;
            if (!segments.TryGetValue(name, out var list)) segments[name] = list = [];
            list.Add((a,b));
        }

        // Ambiguous short forms (e.g. a street and a lane named alike) are not aliases.
        var aliases = new Dictionary<(string,string),string>();
        foreach (string name in segments.Keys)
        {
            var (subject,type) = Parts(name);
            foreach (var key in new[] { (subject,type), (subject,"") })
                if (!aliases.TryAdd(key,name) && aliases[key] != name) aliases[key] = null;
        }
        string Resolve(string street,string number)
        {
            if (segments.ContainsKey(street)) return street;
            string bare = street.EndsWith(" "+number,StringComparison.Ordinal) ? street[..^(number.Length+1)] : street;
            return aliases.GetValueOrDefault(Parts(bare)) ?? street;
        }
        buildings?.Merge(houses,h => (Resolve(h.Name,h.Number),h.Number,"",h.Point),within:boundary);
        var entries = new Dictionary<string,List<(string Number,Pt Point,bool Building)>>();
        foreach (var (street,number,position,building) in houses)
        {
            if (!boundary.Inside(position)) continue;
            string name = Resolve(street,number);
            if (!entries.TryGetValue(name, out var numbers)) entries[name] = numbers = [];
            numbers.Add((number,position,building));
        }
        var index = new List<Street>();
        foreach (string street in segments.Keys.Union(entries.Keys).OrderBy(StreetKey, StreetOrder))
        {
            var selected = entries.TryGetValue(street,out var numbers) ? HouseTargets(numbers) : [];
            Pt center = segments.TryGetValue(street,out var roadsHere)
                ? StreetCenter(roadsHere) : Middle(selected.Select(h => h.Point).ToArray());
            index.Add(new Street(street,center,selected));
        }
        return index;
    }

    public static byte[] Pack(List<Street> streets, Projection projection)
    {
        using var output = new MemoryStream();
        using var writer = new BinaryWriter(output);
        using var pool = new MemoryStream();
        var offsets = new Dictionary<string,int>();
        int Intern(string text)
        {
            if (offsets.TryGetValue(text,out int id)) return id;
            byte[] raw = Encoding.UTF8.GetBytes(text);
            if (raw.Length is < 1 or > 255 || text.Any(char.IsControl))
                throw new InvalidDataException($"Invalid address text: {text}");
            id = (int)pool.Length;
            offsets[text] = id;
            pool.Write(raw);
            pool.WriteByte(0);
            return id;
        }

        int count = streets.Sum(s => s.Houses.Count);
        if (streets.Count is < 1 or > 12000 || count > 120000)
            throw new InvalidDataException("Address index empty or exceeds PSP limits");
        writer.Write("ADR1"u8);
        writer.Write(streets.Count);
        writer.Write(count);
        writer.Write(0); // Pool bytes, patched below
        WriteProjection(writer, projection);
        long firstHouse = 40 + (streets.Count+1)*12;
        int n = 0;
        foreach (var street in streets)
        {
            writer.Write(Intern(street.Name));
            writer.Write(n);
            writer.Write(checked((short)street.Point.X));
            writer.Write(checked((short)street.Point.Y));
            long next = output.Position;
            output.Position = firstHouse + n*8;
            foreach (var (number,point) in street.Houses)
            {
                writer.Write(Intern(number));
                writer.Write(checked((short)point.X));
                writer.Write(checked((short)point.Y));
                n++;
            }
            output.Position = next;
        }
        writer.Write(0);
        writer.Write(n);
        writer.Write(0);
        if (pool.Length > 1048576) throw new InvalidDataException("Address pool exceeds PSP limits");
        output.Position = firstHouse + count*8;
        pool.WriteTo(output);
        output.Position = 12;
        writer.Write((int)pool.Length);
        return output.ToArray();
    }

    public static void WriteProjection(BinaryWriter output, Projection p)
    {
        output.Write(p.Lat);
        output.Write(p.Lon);
        output.Write(p.Scale);
    }

    public static Projection ReadProjection(BinaryReader input) =>
        new(input.ReadDouble(), input.ReadDouble(), input.ReadDouble());

    public static void Save(string path, Action<BinaryWriter> write)
    {
        string dir = Path.GetDirectoryName(Path.GetFullPath(path));
        Directory.CreateDirectory(dir);
        string temporary = Path.Combine(dir, Path.GetRandomFileName());
        try
        {
            using (var stream = new FileStream(temporary, FileMode.CreateNew, FileAccess.Write, FileShare.None, 65536))
            using (var writer = new BinaryWriter(stream))
                write(writer);
            File.Move(temporary, path, true);
        }
        finally { File.Delete(temporary); }
    }

    public static Pt[] Project(OsmPoint[] nodes, Projection p) =>
        nodes.Where(n => n.Valid).Select(n => p.Project(n.Lat,n.Lon)).ToArray();

    public static Pt? AreaCenter(OsmArea area, Projection p) =>
        area.Polygons.Select(r => Project(r.Outer,p)).Where(r => r.Length > 0)
            .Select(r => ((long Area,Pt Point)?)Centroid(r)).Max()?.Point;

    static List<Street> Collect(string pbf, Projection projection, string city, long boundary)
    {
        var rings = new List<Pt[]>();
        var roads = new List<(string,Pt,Pt)>();
        var houses = new List<(string Street,string Number,Pt Point,bool Building)>();
        var buildings = new AddressBuildings();
        string cityKey = Fold(city);

        void House(Dictionary<string,string> tags, Pt point,Pt[] way = null,OsmArea area = null)
        {
            if (!OnMap(point) || !tags.TryGetValue("addr:street",out string street) ||
                !tags.TryGetValue("addr:housenumber",out string raw)) return;
            if (tags.TryGetValue("addr:city",out string town) && Fold(town) != cityKey) return;
            string name = Clean(street), number = Number(raw);
            if (name.Length == 0 || number.Length == 0) return;
            buildings.Add(houses.Count,tags,projection,way,area);
            houses.Add((name,number,point,AddressBuildings.IsBuilding(tags)));
        }

        Osm.Read(pbf,
            node: n =>
            {
                if (n.Tags.ContainsKey("addr:housenumber")) House(n.Tags, projection.Project(n.Lat,n.Lon));
            },
            way: w =>
            {
                string name = Road(w.Tags, false);
                if (name.Length > 0)
                {
                    Pt? previous = null;
                    foreach (var n in w.Nodes)
                    {
                        Pt? next = n.Valid ? projection.Project(n.Lat,n.Lon) : null;
                        if (previous is Pt a && next is Pt b && OnMap(a) && OnMap(b)) roads.Add((name,a,b));
                        previous = next;
                    }
                }
                if (!w.Tags.ContainsKey("addr:housenumber") || w.Nodes.Length == 0 || !w.Nodes[0].Valid ||
                    !OnMap(projection.Project(w.Nodes[0].Lat,w.Nodes[0].Lon))) return;
                Pt[] points = Project(w.Nodes, projection);
                House(w.Tags, points[0] == points[^1] ? Centroid(points).Point : Middle(points),points);
            },
            area: area =>
            {
                if (area.FromWay) return;
                if (area.Id / 2 == boundary)
                {
                    foreach (var poly in area.Polygons)
                    {
                        rings.Add(Project(poly.Outer,projection));
                        foreach (var hole in poly.Holes) rings.Add(Project(hole,projection));
                    }
                }
                else if (area.Tags.ContainsKey("addr:housenumber") && AreaCenter(area,projection) is Pt point)
                    House(area.Tags, point,area:area);
            },
            areaFilter: t => t.ContainsKey("boundary") || t.ContainsKey("addr:housenumber"));

        if (rings.Count == 0) throw new InvalidDataException($"OSM boundary relation {boundary} missing or incomplete");
        return Prepare(rings,roads,houses,buildings);
    }

    public static void Run(string[] args)
    {
        string pbf = null, map = "build/city/map.bin", output = "build/city/addresses.bin";
        long boundary = 1345135;
        for (int i = 0; i < args.Length; i++)
        {
            switch (args[i])
            {
                case "--map": map = args[++i]; break;
                case "--out": output = args[++i]; break;
                case "--boundary": boundary = long.Parse(args[++i]); break;
                default:
                    if (pbf != null || args[i].StartsWith('-')) throw new ArgumentException("Expected a single PBF file");
                    pbf = args[i]; break;
            }
        }
        if (pbf == null) throw new ArgumentException("Expected a PBF file");
        using var reader = new BinaryReader(File.OpenRead(map));
        if (!reader.ReadBytes(4).AsSpan().SequenceEqual("GPS1"u8)) throw new InvalidDataException("Invalid GPS1 file");
        reader.BaseStream.Position = 16;
        Projection projection = ReadProjection(reader);
        string city = Encoding.UTF8.GetString(reader.ReadBytes(32)).Split('\0')[0];
        var index = Collect(pbf,projection,city,boundary);
        byte[] data = Pack(index,projection);
        Save(output,w => w.Write(data));
        Console.WriteLine($"{index.Count} streets, {index.Sum(s => s.Houses.Count)} houses, {data.Length} bytes");
    }
}
