using System.Security.Cryptography;
using System.Text;

namespace Maps;

// MSK1 and WLD1 share a projection, a UTF-8 C string and two demo waypoints.
// Only WLD1 appends a directory name for a shared network.
internal static class Descriptors
{
    internal const string Copyright = "© OpenStreetMap contributors";
    internal const string Source = "https://www.openstreetmap.org/copyright";
    internal const string License = "https://opendatacommons.org/licenses/odbl/1-0/";
    private const string Extracts = "https://download.openstreetmap.fr/extracts/russia/";
    private static readonly double[] Moscow = [55.75024, 37.54172, 55.74560, 37.63030];

    private static string Digest(string file)
    {
        using var stream = File.OpenRead(file);
        return "SHA-256 " + Convert.ToHexStringLower(SHA256.HashData(stream));
    }

    private static string Url(string slug)
    {
        var district = slug is "moscow" or "moscow_oblast" or "ryazan" ? "central" : "volga";
        var file = slug switch { "moscow" or "moscow_oblast" => slug, "mordovia" => "mordovia_republic", _ => slug + "_oblast" };
        return $"{Extracts}{district}_federal_district/{file}-latest.osm.pbf";
    }

    public static int[] Demo(Projection grid, double[] coords)
    {
        var a = grid.Project(coords[0], coords[1]);
        var b = grid.Project(coords[2], coords[3]);
        return [a.X, a.Y, b.X, b.Y];
    }

    public static void Write(string dir, Projection projection, string title, int[] coords, string network = "")
    {
        static byte[] Field(string value)
        {
            byte[] data = new byte[32];
            Encoding.UTF8.GetEncoder().Convert(value, data.AsSpan(0, 31), true, out _, out _, out _);
            return data;
        }
        Directory.CreateDirectory(dir);
        using var file = new BinaryWriter(File.Create(Path.Combine(dir, "map.bin")));
        file.Write(network == null ? "MSK1"u8 : "WLD1"u8);
        file.Write(1);
        file.Write(projection.Lat);
        file.Write(projection.Lon);
        file.Write(projection.Scale);
        file.Write(Field(title));
        foreach (var value in coords) file.Write(value);
        if (network != null) file.Write(Field(network));
    }

    public static void Run(string mode, string[] args)
    {
        string input = "data/osm", output = mode == "link_header" ? "tests/fixtures/links/samara" :
            mode == "region_header" ? "tests/fixtures/maps/moscow" : "build/m5/data";
        string name = "Самарская обл.", source = Url("samara");
        string start = "tests/fixtures/maps/tolyatti/map.bin", finish = "tests/fixtures/maps/syzran/map.bin";
        var grid = new Projection(53.2, 50.1);
        double[] demo = Moscow;
        if (mode == "link_header") input = Path.Combine(input, "samara.osm.pbf");
        for (int i = 0; i < args.Length; i++)
        {
            string Next() => ++i < args.Length ? args[i] : throw new ArgumentException("Missing option value");
            double Number() => double.Parse(Next());
            switch (args[i])
            {
                case "--input": input = Next(); break;
                case "--app" when mode == "highway_data": case "--out" when mode != "highway_data": output = Next(); break;
                case "--demo" when mode == "region_header": demo = [Number(),Number(),Number(),Number()]; break;
                case "--source" when mode == "link_header": source = Next(); break;
                case "--name" when mode == "link_header": name = Next(); break;
                case "--center" when mode == "link_header": grid = new(Number(), Number()); break;
                case "--start" when mode == "link_header": start = Next(); break;
                case "--finish" when mode == "link_header": finish = Next(); break;
                default: throw new ArgumentException($"Unknown {mode} option {args[i]}");
            }
        }
        if (mode == "link_header")
        {
            if (string.IsNullOrWhiteSpace(name) || name.Any(char.IsControl) || Encoding.UTF8.GetByteCount(name) >= 32)
                throw new ArgumentException("Name must fit in 31 UTF-8 bytes");
            int[] coords = [.. Endpoint(start, false, grid), .. Endpoint(finish, true, grid)];
            var notice = new[] { $"{name} | {grid.Lat}, {grid.Lon}", $"{Path.GetFileName(input)} | {Osm.Header(input).Timestamp}",
                Digest(input), source, $"{Copyright} | {Source}", "Derived map database licensed under ODbL 1.0", License, "" };
            Write(output, grid, name, coords, null);
            File.WriteAllText(Path.Combine(output, "MAP-LICENSE.txt"), string.Join(Environment.NewLine, notice));
            return;
        }
        bool region = mode == "region_header";
        List<string> lines = [Copyright, Source, region ? "Derived map and address databases licensed under ODbL 1.0" :
            "Derived databases licensed under ODbL 1.0", License, ""];
        if (region) lines.Insert(0, "Москва и Московская область");
        string[] slugs = region ? ["moscow","moscow_oblast"] :
            ["moscow","moscow_oblast","ryazan","mordovia","penza","ulyanovsk","samara","nizhny_novgorod"];
        foreach (string slug in slugs)
        {
            string path = Path.Combine(input, slug + ".osm.pbf");
            if (slug == "nizhny_novgorod") lines.Add("Additional boundary data for Mordovia only");
            var stamp = Osm.Header(path).Timestamp;
            lines.AddRange([Url(slug), stamp == "" && !region ? "Timestamp unavailable" : stamp, Digest(path), ""]);
        }
        string text = string.Join(Environment.NewLine, lines);
        if (region)
        {
            grid = new(55.65, 37.6);
            Write(output, grid, "Москва", Demo(grid, demo), null);
            File.WriteAllText(Path.Combine(output, "MAP-LICENSE.txt"), text);
            return;
        }
        grid = HighwayAddresses.Grid;
        void Save(string slug, string title, params double[] route)
        {
            string dir = Path.Combine(output, slug == null ? "links/m5" : "maps/" + slug);
            Write(dir, grid, title, Demo(grid, route), slug == null ? "" : "m5");
            File.WriteAllText(Path.Combine(dir, "MAP-LICENSE.txt"), text);
            if (slug != null)
                File.WriteAllText(Path.Combine(dir, "name.txt"),
                    (slug == "moscow" ? "Москва и область" : HighwayAddresses.Regions[slug]) + Environment.NewLine);
        }
        Save(null, "Между городами", 53.5152, 49.2672, Moscow[2], Moscow[3]);
        Save("moscow", "Москва", Moscow);
        Save("ryazan", "Рязанская обл.", 54.6142, 39.7126, 54.6296, 39.7461);
        Save("mordovia", "Мордовия", 54.1811, 45.1668, 54.1876, 45.2026);
        Save("penza", "Пензенская обл.", 53.1958, 45.0198, 53.2129, 45.0009);
        Save("ulyanovsk", "Ульяновская обл.", 54.317, 48.399, 54.275, 48.303);
        Save("samara", "Самарская обл.", 53.1955, 50.1002, 53.2125, 50.1634);
    }

    private static int[] Endpoint(string path, bool end, Projection grid)
    {
        using var f = new BinaryReader(File.OpenRead(path));
        if (!f.ReadBytes(4).AsSpan().SequenceEqual("GPS1"u8)) throw new InvalidDataException($"Expected GPS1: {path}");
        f.BaseStream.Position = 16;
        double lat = f.ReadDouble(), lon = f.ReadDouble(), scale = f.ReadDouble();
        if (!(scale > 0 && scale <= 111320)) throw new InvalidDataException($"Bad projection: {path}");
        f.BaseStream.Position = end ? 80 : 72;
        int x = checked((int)Math.Round((lon + f.ReadInt32()/scale - grid.Lon) * grid.Scale));
        int y = checked((int)Math.Round((grid.Lat - lat) * 111320 + f.ReadInt32()));
        if (x is < -196608 or >= 196608 || y is < -196608 or >= 196608)
            throw new InvalidDataException($"Endpoint lies outside the atlas: {path}");
        return [x, y];
    }
}
