using System.Globalization;
using System.Diagnostics;
using System.IO.Compression;
using System.Text;
using System.Text.Json;

namespace Maps;

internal static class MapTests
{
    private static void Check(bool success, string message)
    {
        if (!success) throw new InvalidDataException(message);
    }

    private static void Main(string[] args)
    {
        CultureInfo.CurrentCulture = CultureInfo.InvariantCulture;
        if (args is ["--split-export",var engine,var directory])
        {
            PartExportTests.Run(Path.GetFullPath(engine), Path.GetFullPath(directory));
            return;
        }
        if (args is ["--parking-report",var game,var stage,var report])
        {
            ParkingTests.Report(game,stage,report);
            return;
        }
        if (args is ["--indexes"])
        {
            TransitTests.Run();
            ParkingTests.Run();
            return;
        }
        if (args.Length != 0)
        {
            if (args.Length != 2 || args[0] != "--engine")
                throw new ArgumentException("Expected --engine PATH, --indexes or --parking-report GAME STAGE OUTPUT.tsv");
            var work = Directory.CreateTempSubdirectory("GPS проба ");
            try { Smoke(Path.GetFullPath(args[1]), work.FullName); }
            finally { work.Delete(true); }
            Console.WriteLine("Exporter smoke test passed.");
            return;
        }
        RoutingTests.Run();
        SeasonTests.Run();
        TransitTests.Run();
        ParkingTests.Run();
        AddressTests.Run();
        NamesTests.Run();
        SplitTests.Run();
        TrackTests.Run();
        GpsMapTests.Run();
        BorderNodeTests.Run();
        BorderGraphTests.Run();
        Geometry();
        Console.WriteLine("Routing, addresses, multilingual names, map splitting and geometry passed.");
        VoiceTests.Run();
    }

    private static void Geometry()
    {
        var areas = new List<OsmArea>();
        var build = new Areas(areas.Add, null);
        OsmPoint P(int x, int y) => new(10*x + y, y, x);
        void Way(int id, params OsmPoint[] points) => build.Add(new(id, points, new() { ["building"] = "yes" }));
        // A shared vertex joins two exteriors. A true crossing must not be filled.
        Way(1,P(1,1),P(4,1),P(4,4),P(7,4),P(7,7),P(4,7),P(4,4),P(1,4),P(1,1));
        Check(areas.Single().Polygons.Length == 2, "Touching exteriors");
        Way(2,P(1,1),P(4,4),P(1,3),P(4,1),P(1,1));
        Check(areas.Count == 1, "Self-intersection");
        build.Register(new(12, [new(3,'w',"outer"),new(4,'w',"inner"),new(5,'w',"inner")], new() { ["type"]="multipolygon" }));
        Way(3,P(0,0),P(9,0),P(9,9),P(0,9),P(0,0));
        Way(4,P(1,1),P(4,1),P(4,4),P(1,4),P(1,1));
        Way(5,P(4,1),P(7,1),P(7,4),P(4,4),P(4,1));
        Check(areas.Single(a => !a.FromWay).Polygons.Single().Holes.Single().Length == 7, "Shared courtyard edge");
    }

    private static void Road(string file, int first, string name, string english, bool winter = false)
    {
        var points = Enumerable.Range(first, 20 + (first == 1 ? 0 : 1)).Select(i => new OsmPoint(i, 53, 50+i/1000d)).ToArray();
        var ways = new List<OsmWay> { new(100 + first, points, new() { ["name"] = name, ["highway"] = "residential", ["name:en"] = english }) };
        OsmRelation[] lines = [];
        if (winter)
        {
            ways[0].Tags["toll:motorcar"] = "yes";
            ways[0].Tags["surface"] = "gravel";
            var branch = Enumerable.Range(101, 10).Select(i => new OsmPoint(i, 53 + (i-100)/1000d, points[10].Lon)).ToArray();
            ways.Add(new(300, [points[10], ..branch], new() { ["highway"]="footway", ["winter_road"]="yes" }));
            points = [..points, ..branch];
            // The western stop lives only in the first PBF. Transit must
            // join both inputs once and share its file across the seasons.
            lines = [new(400, [new(1,'n',"stop"), new(40,'n',"stop")],
                new() { ["type"]="route", ["route"]="subway", ["public_transport:version"]="2", ["ref"]="М1" })];
        }
        var nodes = points.Select(p => new OsmNode(p.Id,p.Lat,p.Lon,new())).ToArray();
        nodes[2].Tags["amenity"] = "parking";
        nodes[2].Tags["fee"] = winter ? "yes" : "no";
        foreach (var node in nodes.Where(n => n.Id is 1 or 40))
        {
            node.Tags["railway"] = "stop";
            node.Tags["name"] = node.Id == 1 ? "Запад" : "Восток";
        }
        TestPbf.Write(file, nodes, ways.ToArray(), lines);
    }

    private static void CheckOptions(string folder)
    {
        foreach (var dir in new[] {folder, Path.Combine(folder,"winter")})
            foreach (int mode in new[]{1,2,4})
            {
                string road = Path.Combine(dir,$"roads{mode}.bin");
                string opt = Path.Combine(dir,$"opt{mode}.bin");
                Check(File.Exists(road) == File.Exists(opt), $"Missing or orphaned {opt}");
                if (!File.Exists(road)) continue;
                var header = File.ReadAllBytes(road);
                using var options = new RoadOptions(opt, mode, BitConverter.ToInt32(header,20), header.Length);
            }
    }

    private static void Smoke(string engine, string work)
    {
        string left = Path.Combine(work, "Запад.osm.pbf"), right = Path.Combine(work, "Восток.osm.pbf");
        string config = Path.Combine(work, "сборка.json");
        string output = Path.Combine(work, "Мои карты"), name = "Проверка двух смежных карт";
        double[] center = null, demo = [53,50.001,53,50.040];
        Road(left, 1, "Лесная улица", "Forest Street");
        Road(right, 20, "Озёрная улица", "Lake Street");
        string Build(int code = 0, bool container = false, int volumeMiB = 1900)
        {
            var json = JsonSerializer.Serialize(new {inputs = new[]{left,right}, name, output, center, demo, container, volumeMiB});
            File.WriteAllText(config, json, new UTF8Encoding(true));
            var start = new ProcessStartInfo(engine)
            {
                UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true,
                StandardOutputEncoding = Encoding.UTF8, WorkingDirectory = work,
                ArgumentList = { "--config", config }
            };
            start.Environment["PATH"] = Environment.SystemDirectory;
            using var proc = Process.Start(start);
            var log = proc.StandardOutput.ReadToEndAsync();
            if (!proc.WaitForExit(90000)) { proc.Kill(true); throw new TimeoutException("Test export timed out"); }
            string text = log.GetAwaiter().GetResult();
            Check(proc.ExitCode == code, text);
            if (code != 0)
            {
                Check(text.Contains(code == 2 ? "CANCELLED " : "ERROR "), text);
                return null;
            }
            var lines = text.Split(['\r','\n'],StringSplitOptions.RemoveEmptyEntries);
            var steps = lines.Where(s => s.StartsWith("PROGRESS ")).Select(s => int.Parse(s.Split(' ')[1])).ToArray();
            Check(lines[^1].StartsWith("RESULT ") && steps.SequenceEqual(steps.Order()) && steps[^1] == 100, text);
            return lines[^1][7..];
        }

        string first = Build();
        string game = Path.Combine(output, "GPS_VEC"), maps = Path.Combine(game, "maps");
        byte[] Read(string file) => File.ReadAllBytes(Path.Combine(first, file));
        Check(Path.GetDirectoryName(first) == maps, "Installation path");
        Check(File.ReadAllBytes(Path.Combine(game,"voice_en.bin")).AsSpan().StartsWith("VPS2"u8), "English voice");
        Check(File.ReadAllText(Path.Combine(game,"languages/en.ini")).Contains("NAME=English"), "Language");
        Check(File.ReadAllText(Path.Combine(first,"name.txt")).Trim() == name, "Map title");
        byte[] header = Read("map.bin");
        Check(header.Length == 112 && header.AsSpan().StartsWith("WLD1"u8) &&
            header.AsSpan(80).SequenceEqual(new byte[32]), "Map header");
        var parking = Read("parking.bin");
        Check(parking.Length == 56 && parking.AsSpan().StartsWith("PRK1"u8) &&
              BitConverter.ToInt32(parking,4) == 2 && parking.AsSpan(8,24).SequenceEqual(header.AsSpan(8,24)) &&
              BitConverter.ToInt32(parking,40) == 1 && BitConverter.ToInt32(parking,52) == 1, "Parking from both inputs");
        var tiles = Read("tiles.bin");
        var labels = Read("tiles.lbl");
        Check(tiles.AsSpan().StartsWith("VTA2"u8) && labels.AsSpan().StartsWith("LBL1"u8) &&
              BitConverter.ToUInt32(labels,4) == tiles.Length, "Atlas");
        var address = Read("addresses.bin");
        Check(address.AsSpan().StartsWith("ADR2"u8) && BitConverter.ToInt32(address,4) == 2 &&
              BitConverter.ToInt32(address,8) == 0, "Street count");
        using (var index = new BinaryReader(new MemoryStream(Read("tiles.nam"))))
        {
            Check(index.ReadBytes(4).AsSpan().SequenceEqual("NAM1"u8) && index.ReadInt32() == 1, "Languages");
            Check(Encoding.UTF8.GetString(index.ReadBytes(16)).TrimEnd('\0') == "en", "Expected English names");
            int offset = index.ReadInt32(), len = index.ReadInt32(), size = index.ReadInt32();
            Check(index.ReadInt32() == 4, "Name count");
            index.BaseStream.Position = offset;
            using var z = new ZLibStream(new MemoryStream(index.ReadBytes(len)), CompressionMode.Decompress);
            var bytes = new byte[size];
            z.ReadExactly(bytes);
            string raw = Encoding.UTF8.GetString(bytes);
            Check(z.ReadByte() == -1 && raw.Contains("Лесная улица\0Forest Street\0") &&
                  raw.Contains("Озёрная ул.\0Lake Street\0"), "Street translations");
        }
        foreach (int mode in new[]{1,2,4})
            Check(Read($"roads{mode}.bin").AsSpan().StartsWith("MCZ2"u8), "Roads");
        CheckOptions(first);
        Check(!File.Exists(Path.Combine(first, "transit.bin")), "Stations without a service created a transit file");
        Check(!File.Exists(Path.Combine(first, "seasons.bin")) && !Directory.Exists(Path.Combine(first, "winter")),
            "All-year roads duplicated");
        var custom = new[] { "voice_ru.bin", "voice_en.bin", "languages/it.ini" };
        foreach (var f in custom) File.WriteAllText(Path.Combine(game,f), "custom " + f);
        output = game;
        demo = null;
        Road(right, 20, "Озёрная улица", "Lake Street", winter: true);
        string second = Build();
        CheckOptions(second);
        parking = File.ReadAllBytes(Path.Combine(second,"parking.bin"));
        Check(parking.Length == 56 && BitConverter.ToInt32(parking,52) == 2 &&
              !File.Exists(Path.Combine(second,"winter","parking.bin")), "Shared parking data");
        byte[] transit = File.ReadAllBytes(Path.Combine(second,"transit.bin"));
        Check(transit.AsSpan().StartsWith("TRN1"u8) && BitConverter.ToInt32(transit,8)==2 &&
              BitConverter.ToInt32(transit,12)==1 && BitConverter.ToInt32(transit,16)==2 &&
              Encoding.UTF8.GetString(transit).Contains("Запад\0Восток\0") &&
              !File.Exists(Path.Combine(second,"winter","transit.bin")), "Shared transit data");
        var metadata = File.ReadAllBytes(Path.Combine(second, "seasons.bin"));
        Check(metadata.Length == 28 && metadata.AsSpan().StartsWith("SEAS"u8), "Season header");
        for (int i = 0; i < 3; i++)
        {
            string file = $"roads{1 << i}.bin";
            var summer = new FileInfo(Path.Combine(second, file));
            var winter = new FileInfo(Path.Combine(second, "winter", file));
            Check(BitConverter.ToUInt32(metadata, 4 + 4*i) == summer.Length, "Summer size");
            Check(winter.Exists == (i == 1) && BitConverter.ToUInt32(metadata, 16 + 4*i) ==
                (winter.Exists ? winter.Length : 0), "Winter profile mask");
        }
        Check(second != first && Path.GetDirectoryName(second) == maps, "Duplicate export overwrote original");
        foreach (var f in custom) Check(File.ReadAllText(Path.Combine(game,f)) == "custom " + f, "Overwrote " + f);
        Check(header.SequenceEqual(Read("map.bin")), "Changed map");
        Build(1,true,0);
        Build(1,true,2048);
        string packed=Build(0,true);
        Check(File.Exists(packed) && packed.EndsWith(".gpsmap"), "Missing GPS map");
        GpsMap.Verify(packed);
        demo = [53,50.001,54,51]; Build(1);
        demo = null; center = [1,1]; Build(1);
        center = null;
        File.WriteAllText(left, "broken PBF"); Build(1);
        File.WriteAllText(config + ".cancel", ""); Build(2);
        Check(Directory.GetFileSystemEntries(maps).ToHashSet().SetEquals([first,second,packed]), "Partial map left behind");
    }
}
