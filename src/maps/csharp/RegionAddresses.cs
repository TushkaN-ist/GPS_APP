using System.Text.RegularExpressions;
using Pt = (int X,int Y);
using static Maps.Addresses;

namespace Maps;

internal static class RegionAddresses
{
    const string Moscow = "Московская область";
    static readonly HashSet<string> Settlements = ["city","town","village","hamlet","isolated_dwelling","allotments"];
    static readonly Regex Prefix = new(@"^г(?:ород)?[. ]+", RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);
    static readonly Regex Village = new(@"^(?:деревня|село|пос[её]лок|р[.]?п[.]?|дер[.]|д[.]|с[.]|пос[.])\s+",
        RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);
    static string Locality(string name) => Village.Replace(Prefix.Replace(name,""),"");
    static bool Major(string kind) => kind is "city" or "town";

    internal readonly record struct Entry(string Number, Pt Point, bool Building);
    readonly record struct Site(string Name,string Kind,Pt Point);
    readonly record struct Shape(string Name,string Kind,List<Pt[]> Rings);
    readonly record struct Row(string Street,string City,Entry Entry,string Town = null);

    // Building rings are temporary. Only the resolved address rows and
    // settlement geometry are cached for later packing.
    sealed class Data
    {
        public readonly List<Site> Places = [];
        public readonly List<Shape> Polygons = [];
        public readonly List<Row> Rows = [];
        public readonly AddressBuildings Buildings = new();
        readonly HashSet<string> strings = [];

        string Intern(string text)
        {
            if (strings.TryGetValue(text,out string existing)) return existing;
            strings.Add(text);
            return text;
        }

        public void Extract(string file,Projection projection,int half)
        {
            Console.WriteLine($"Reading {file}");
            bool Within(Pt p) => p.X >= -half && p.X < half && p.Y >= -half && p.Y < half;
            void House(Dictionary<string,string> tags, Pt p,Pt[] way = null,OsmArea area = null)
            {
                if (!Within(p)) return;
                string city = tags.GetValueOrDefault("addr:city","");
                string street = tags.GetValueOrDefault("addr:street","");
                if (street.Length == 0) street = tags.GetValueOrDefault("addr:place","");
                if (street.Length == 0) street = city;
                if (street.Length == 0) return;
                string number = Number(tags["addr:housenumber"]);
                if (number.Length == 0) return;
                street = Clean(street);
                if (street.Length == 0) return;
                Buildings.Add(Rows.Count,tags,projection,way,area);
                Rows.Add(new Row(Intern(street),Intern(Clean(city)),
                    new Entry(Intern(number),p,AddressBuildings.IsBuilding(tags))));
            }

            Osm.Read(file,
                node: n =>
                {
                    if (n.Tags.TryGetValue("place",out string kind) && Settlements.Contains(kind) &&
                        n.Tags.TryGetValue("name",out string name) && name.Length > 0)
                        Places.Add(new Site(Clean(name),kind,projection.Project(n.Lat,n.Lon)));
                    if (n.Tags.ContainsKey("addr:housenumber")) House(n.Tags,projection.Project(n.Lat,n.Lon));
                },
                way: way =>
                {
                    string road = Road(way.Tags,true);
                    bool house = way.Tags.ContainsKey("addr:housenumber");
                    if (road.Length == 0 && !house) return;
                    var pts = Project(way.Nodes,projection);
                    if (road.Length > 0 && pts.Length >= 2)
                    {
                        Pt center = Middle(pts);
                        if (Within(center)) Rows.Add(new Row(Intern(road),"",new Entry("",center,false)));
                    }
                    if (house && pts.Length > 0)
                        House(way.Tags,pts[0] == pts[^1] ? Centroid(pts).Point : Middle(pts),pts);
                },
                area: area =>
                {
                    if (area.Tags.TryGetValue("place",out string kind) && Settlements.Contains(kind) &&
                        area.Tags.TryGetValue("name",out string name) && name.Length > 0)
                    {
                        foreach (var poly in area.Polygons)
                        {
                            Pt[] outer = Project(poly.Outer,projection);
                            if (outer.Length < 4) continue;
                            var rings = new List<Pt[]> { outer };
                            foreach (var hole in poly.Holes)
                            {
                                var ring = Project(hole,projection);
                                if (ring.Length >= 4) rings.Add(ring);
                            }
                            Polygons.Add(new Shape(Clean(name),kind,rings));
                        }
                    }
                    if (!area.FromWay && area.Tags.ContainsKey("addr:housenumber") &&
                        AreaCenter(area,projection) is Pt point) House(area.Tags,point,area:area);
                },
                areaFilter: t => t.ContainsKey("place") || t.ContainsKey("addr:housenumber"));
            Console.WriteLine($"{Places.Count} localities, {Polygons.Count} boundaries, {Rows.Count} street and house rows");
        }

        public Dictionary<string,int> Priorities()
        {
            var ranks = new Dictionary<string,int> { ["Москва"] = 0 };
            foreach (var shape in Polygons)
                if (Major(shape.Kind)) ranks.TryAdd(Locality(shape.Name),shape.Kind == "city" ? 1 : 2);
            foreach (var site in Places)
                if (Major(site.Kind)) ranks.TryAdd(Locality(site.Name),site.Kind == "city" ? 1 : 2);
            return ranks;
        }

        public void Assign(string fallback,int half)
        {
            var sites = new AddressPoints(Places.Select(p => new AddressPlace(Locality(p.Name),p.Point)));
            var index = new Dictionary<Pt,List<(string Name, AddressBoundary Boundary, bool Allotment)>>();
            foreach (var shape in Polygons)
            {
                var boundary = new AddressBoundary(shape.Rings);
                string name = Locality(shape.Name);
                // Relations can extend well outside the extract. Only index
                // 4 km cells that can contain an address on this map.
                int minX = Math.Max(-half,boundary.MinX) >> 12, maxX = Math.Min(half-1,boundary.MaxX) >> 12;
                int minY = Math.Max(-half,boundary.MinY) >> 12, maxY = Math.Min(half-1,boundary.MaxY) >> 12;
                for (int x = minX; x <= maxX; x++)
                    for (int y = minY; y <= maxY; y++)
                    {
                        if (!index.TryGetValue((x,y),out var list)) index[(x,y)] = list = [];
                        list.Add((name,boundary,shape.Kind == "allotments"));
                    }
            }
            // Some OSM places reuse the exact ring of a garden association.
            // Resolve equal areas consistently for every address in that ring.
            foreach (var list in index.Values)
                list.Sort((a,b) =>
                {
                    int cmp = a.Boundary.Area.CompareTo(b.Boundary.Area);
                    if (cmp == 0) cmp = a.Allotment.CompareTo(b.Allotment);
                    return cmp != 0 ? cmp : string.CompareOrdinal(a.Name,b.Name);
                });

            string Lookup(Pt p)
            {
                if (index.TryGetValue((p.X >> 12,p.Y >> 12), out var regions))
                    foreach (var (name,shape,_) in regions)
                        if (shape.Inside(p,true)) return name;
                var (nearest,distance) = sites.Nearest(p);
                return distance <= 3500 ? nearest.Name : fallback;
            }

            for (int i = 0; i < Rows.Count; ++i)
            {
                Row row = Rows[i];
                string town = row.City.Length == 0 ? "" : Locality(row.City);
                if (town.Length == 0) town = Lookup(row.Entry.Point);
                Rows[i] = row with { Town = Intern(town) };
            }
        }

        // AC02 contains the rows after resolving businesses against building
        // footprints. AC01 has neither that information nor the original rings.
        // The interactive exporter never writes a persistent address cache.
        public void WriteCache(string path,Projection projection,int half)
        {
            Save(path,writer =>
            {
                writer.Write("AC02"u8);
                WriteProjection(writer,projection);
                writer.Write(half);
                writer.Write(Places.Count);
                foreach (var place in Places)
                {
                    writer.Write(place.Name); writer.Write(place.Kind);
                    writer.Write(place.Point.X); writer.Write(place.Point.Y);
                }
                writer.Write(Polygons.Count);
                foreach (var shape in Polygons)
                {
                    writer.Write(shape.Name); writer.Write(shape.Kind);
                    writer.Write(shape.Rings.Count);
                    foreach (var ring in shape.Rings)
                    {
                        writer.Write(ring.Length);
                        foreach (var p in ring) { writer.Write(p.X); writer.Write(p.Y); }
                    }
                }
                writer.Write(Rows.Count);
                foreach (var row in Rows)
                {
                    writer.Write(row.Street); writer.Write(row.City); writer.Write(row.Town);
                    writer.Write(row.Entry.Number);
                    writer.Write(row.Entry.Point.X); writer.Write(row.Entry.Point.Y);
                    writer.Write(row.Entry.Building);
                }
            });
        }

        public void ReadCache(string path,Projection projection,int half)
        {
            using var reader = new BinaryReader(File.OpenRead(path));
            if (!reader.ReadBytes(4).AsSpan().SequenceEqual("AC02"u8) ||
                ReadProjection(reader) != projection || reader.ReadInt32() != half)
                throw new InvalidDataException("Incompatible address cache. Rebuild without --reuse or --repack.");
            Pt Point() => (reader.ReadInt32(),reader.ReadInt32());
            int Count(int bytes = 1)
            {
                int count = reader.ReadInt32();
                if (count < 0 || count > (reader.BaseStream.Length-reader.BaseStream.Position)/bytes)
                    throw new InvalidDataException("Bad address cache length");
                return count;
            }
            int sites = Count();
            for (int i = 0; i < sites; ++i) Places.Add(new Site(reader.ReadString(),reader.ReadString(),Point()));
            int polygons = Count();
            for (int i = 0; i < polygons; ++i)
            {
                string name = reader.ReadString(), kind = reader.ReadString();
                var rings = new List<Pt[]>();
                int n = Count();
                for (int j = 0; j < n; ++j)
                {
                    var ring = new Pt[Count(8)];
                    for (int k = 0; k < ring.Length; ++k) ring[k] = Point();
                    rings.Add(ring);
                }
                Polygons.Add(new Shape(name,kind,rings));
            }
            int rows = Count();
            for (int i = 0; i < rows; ++i)
            {
                string street = Intern(reader.ReadString()), city = Intern(reader.ReadString()), town = Intern(reader.ReadString());
                var entry = new Entry(Intern(reader.ReadString()),Point(),reader.ReadBoolean());
                Rows.Add(new Row(street,city,entry,town));
            }
            if (reader.BaseStream.Position != reader.BaseStream.Length) throw new InvalidDataException("Bad address cache size");
        }
    }

    static readonly string[] Compass = ["С","СВ","В","ЮВ","Ю","ЮЗ","З","СЗ"];

    // Split distant namesakes before packing the street pages. Adjacent
    // 2 km cells form a cluster, so a long continuous road is not split.
    internal static IEnumerable<(string Label, List<Entry> Points)> Districts(
        List<Entry> rows,string street,string town,AddressPoints cities)
    {
        var cells = new Dictionary<Pt,List<Entry>>();
        foreach (var row in rows)
        {
            Pt cell = ((int)Math.Floor(row.Point.X/2000.0),(int)Math.Floor(row.Point.Y/2000.0));
            if (!cells.TryGetValue(cell,out var list)) cells[cell] = list = [];
            list.Add(row);
        }
        if (cells.Count == 1) { yield return (town,rows); yield break; }

        var parts = new List<List<Entry>>();
        foreach (var cell in cells.Keys.Reverse().ToArray())
        {
            if (!cells.Remove(cell,out var points)) continue;
            var queue = new List<Pt> { cell };
            for (int i = 0; i < queue.Count; i++)
            {
                var (x,y) = queue[i];
                for (int dx = -1; dx <= 1; dx++)
                    for (int dy = -1; dy <= 1; dy++)
                    {
                        Pt next = (x+dx,y+dy);
                        if (!cells.Remove(next,out var nearby)) continue;
                        queue.Add(next);
                        points.AddRange(nearby);
                    }
            }
            parts.Add(points);
        }
        if (parts.Count == 1) { yield return (town,rows); yield break; }
        var used = new HashSet<string>();
        foreach (var points in parts.OrderByDescending(list => list.Count))
        {
            Pt p = Middle(points.Select(row => row.Point).ToArray());
            var (city,distance) = cities.Nearest(p);
            string label = town;
            if (city.Name != town || used.Contains(town) || street == town)
            {
                int side = (int)Math.Round(Math.Atan2(p.X-city.Point.X,city.Point.Y-p.Y)*4/Math.PI) & 7;
                string where = $"{city.Name}, {Compass[side]} {(int)Math.Round(distance/1000)} км";
                label = street == town ? where : $"{town} ({where})";
                if (used.Contains(label)) label += $" #{used.Count+1}";
            }
            used.Add(label);
            yield return (label,points);
        }
    }

    static void WriteStreet(AddressWriter writer,string street,string town,List<Entry> cluster)
    {
        var roads = cluster.Where(r => r.Number.Length == 0).Select(r => r.Point).ToArray();
        var entries = HouseTargets(cluster.Where(r => r.Number.Length != 0).Select(r => (r.Number,r.Point,r.Building)));
        Pt center = roads.Length > 0 ? Middle(roads) : Middle(entries.Select(e => e.Point).ToArray());
        writer.Add(writer.Name(street), writer.Name(town), center, entries);
    }

    static void Pack(Data data, Projection projection,string target)
    {
        var cities = new AddressPoints(data.Places.Where(s => Major(s.Kind))
            .Select(s => new AddressPlace(s.Name,s.Point)).Distinct());
        var ranks = data.Priorities();
        var groups = new Dictionary<(string Street,string Town),List<Entry>>();
        foreach (var row in data.Rows)
        {
            if (row.Town.Length == 0) continue;
            var group = (row.Street,row.Town);
            if (!groups.TryGetValue(group,out var list)) groups[group] = list = [];
            list.Add(row.Entry);
        }
        var order = groups.Keys.OrderBy(pair => ranks.GetValueOrDefault(pair.Town,3))
            .ThenBy(pair => StreetKey(pair.Street),StreetOrder)
            .ThenBy(pair => Fold(pair.Town),Natural)
            .ThenBy(pair => pair.Town,StringComparer.Ordinal);
        using var writer = new AddressWriter();
        foreach (var (street,town) in order)
        {
            var rows = groups[(street,town)];
            rows.Sort((a,b) =>
            {
                int result = string.CompareOrdinal(a.Number,b.Number);
                if (result == 0) result = b.Building.CompareTo(a.Building);
                return result == 0 ? a.Point.CompareTo(b.Point) : result;
            });
            foreach (var (label,cluster) in Districts(rows,street,town,cities))
                WriteStreet(writer,street,label,cluster);
        }
        writer.Save(target,projection);
    }

    public static bool Build(string[] files,Projection projection,int half,string fallback,int[] demo,string target,
        Action<int,string> progress) => Compile(files,projection,half,fallback,demo,target,progress,null);

    internal static bool Compile(string[] files,Projection projection,int half,string fallback,int[] demo,string target,
        Action<int,string> progress,string cache,bool reuse = false,bool repack = false)
    {
        progress?.Invoke(55,"Чтение улиц и домов");
        var data = new Data();
        if (reuse || repack) data.ReadCache(cache,projection,half);
        else foreach (string file in files) data.Extract(file,projection,half);
        if (data.Rows.Count == 0)
        {
            Console.WriteLine("Предупреждение. В исходных данных нет названий улиц и адресов.");
            return false;
        }
        if (!data.Places.Any(place => Major(place.Kind)))
        {
            Pt anchor = demo == null ? data.Rows[0].Entry.Point : (demo[0],demo[1]);
            data.Places.Add(new Site(fallback,"town",anchor));
        }
        progress?.Invoke(63,"Привязка адресов к населённым пунктам");
        if (!repack)
        {
            data.Assign(fallback,half);
            if (!reuse)
                data.Buildings.Merge(data.Rows,r => (r.Street,r.Entry.Number,r.Town,r.Entry.Point),r => r.City.Length>0);
            if (cache != null) data.WriteCache(cache,projection,half);
        }
        progress?.Invoke(66,"Индекс поиска по улицам и домам");
        Pack(data,projection,target);
        return true;
    }

    internal static void BuildMoscow(string[] files,string target,string cache,bool reuse=false,bool repack=false)
    {
        if (!Compile(files,new Projection(55.65,37.6),196608,Moscow,null,target,null,cache,reuse,repack))
            throw new InvalidDataException("Empty regional address index");
    }

    public static void Run(string[] args)
    {
        var files = new List<string>();
        bool reuse = false, repack = false;
        string target = "tests/fixtures/maps/moscow/addresses.bin", cache = "build/regional/addresses.adrcache";
        for (int i = 0; i < args.Length; i++)
        {
            switch (args[i])
            {
                case "--out": target = args[++i]; break;
                case "--cache": cache = args[++i]; break;
                case "--reuse": reuse = true; break;
                case "--repack": repack = true; break;
                default:
                    if (args[i].StartsWith('-')) throw new ArgumentException($"Unknown argument {args[i]}");
                    files.Add(args[i]); break;
            }
        }
        if (files.Count == 0 && !(reuse || repack)) throw new ArgumentException("Expected one or more PBF files");
        BuildMoscow(files.ToArray(),target,cache,reuse,repack);
    }
}
