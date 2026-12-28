using static Maps.Profiles;

namespace Maps;

internal static class SeasonTests
{
    static void Check(bool success, string message)
    {
        if (!success) throw new Exception("Seasonal routing: " + message);
    }

    static void Access(Dictionary<string,string> tags, int summer, int winter, int? winterBack = null)
    {
        var a = SeasonRoads.Directions(tags, RoadSeason.Summer, out _);
        var b = SeasonRoads.Directions(tags, RoadSeason.Winter, out _);
        Check(a == (summer, summer) && b == (winter, winterBack ?? winter), string.Join(", ", tags));
    }

    static int[] Edges(string path)
    {
        using var file = new BinaryReader(File.OpenRead(path));
        int nodes = file.ReadInt32(), edges = file.ReadInt32();
        file.BaseStream.Position = 12L + (nodes + 1L) * 12;
        var masks = new int[edges];
        for (int i = 0; i < edges; i++)
        {
            file.BaseStream.Seek(6, SeekOrigin.Current);
            masks[i] = file.ReadByte();
            file.ReadByte();
        }
        Array.Sort(masks);
        return masks;
    }

    public static void Run()
    {
        Access(new() { ["highway"]="residential", ["seasonal"]="yes" }, All, All);
        Access(new() { ["highway"]="track", ["winter_road"]="yes" }, 0, Foot | Bike);
        Access(new() { ["highway"]="path", ["ice_road"]="path" }, 0, Foot | Bike);
        Access(new() { ["highway"]="path", ["ice_road"]="no" }, Foot | Bike, Foot | Bike);
        Access(new() { ["highway"]="unclassified", ["ice_road"]="1", ["oneway"]="yes" }, 0, All, Foot);
        Access(new() { ["highway"]="tertiary", ["surface"]="ice", ["access"]="private" }, 0, 0);
        Access(new() { ["highway"]="footway", ["seasonal"]="winter" }, 0, Foot);
        Access(new() { ["highway"]="cycleway", ["seasonal"]="summer" }, Bike, 0);
        Access(new() { ["highway"]="path", ["seasonal"]="spring;summer;autumn" }, Foot | Bike, 0);
        Access(new() { ["highway"]="path", ["summer_road"]="yes", ["winter_road"]="yes" }, 0, 0);
        Access(new() { ["highway"]="secondary", ["motor_vehicle:conditional"]="no @ (winter)" }, All, Foot | Bike);
        Access(new() { ["highway"]="secondary", ["access"]="no", ["winter_road"]="yes",
                       ["access:conditional"]="yes @ (weight<=20 AND Jan 21-Jan 31)" }, 0, 0);
        Access(new() { ["highway"]="tertiary", ["access"]="no", ["winter_road"]="yes",
                       ["motor_vehicle"]="designated", ["access:conditional"]="yes @ (weight<=5 AND Jan 11-Jan 20)" }, 0, 0);
        Access(new() { ["route"]="ferry", ["ferry"]="secondary", ["seasonal"]="winter" }, 0, 0);
        Access(new() { ["route"]="ferry", ["highway"]="secondary", ["seasonal"]="winter" }, 0, 0);
        Access(new() { ["route"]="ferry", ["highway"]="residential" }, 0, 0);
        Access(new() { ["route"]="ferry", ["ice_road"]="yes" }, 0, 0);
        Access(new() { ["route"]="ferry", ["ice_road"]="yes", ["motor_vehicle"]="yes" }, 0, Car);
        Access(new() { ["route"]="ferry", ["ice_road"]="yes", ["ferry"]="tertiary",
                       ["motor_vehicle"]="no", ["foot"]="no" }, 0, Bike);
        Access(new() { ["route"]="ferry", ["highway"]="tertiary", ["ice_road"]="yes" }, 0, All);
        Check(SeasonRoads.NodeAccess(new() { ["access:conditional"]="no @ winter" }, RoadSeason.Winter) == 0,
              "winter gate");
        var tmp = Directory.CreateTempSubdirectory("gps-season-");
        try
        {
            string dir = tmp.FullName, source = Path.Combine(dir, "test.osm.pbf");
            string raw = Path.Combine(dir, "raw.bin");
            var p = Enumerable.Range(1, 5).Select(i => new OsmPoint(i, 55.65, 37.6 + i / 1000d)).ToArray();
            TestPbf.Write(source, p.Select(n => new OsmNode(n.Id, n.Lat, n.Lon, new())).ToArray(),
            [
                new(10, p[..2], new() { ["highway"]="residential" }),
                new(11, p[1..3], new() { ["highway"]="track", ["winter_road"]="yes" }),
                new(12, p[2..4], new() { ["highway"]="footway", ["seasonal"]="summer" }),
                new(13, p[3..], new() { ["route"]="ferry", ["ice_road"]="yes", ["ferry"]="secondary", ["foot"]="no" })
            ]);
            Graph.Run(["--out", dir, source]);
            Check(Edges(raw).SequenceEqual([2, 2, 7, 7]), "summer by default");
            Graph.Run(["--no-winter", "--resume", "--out", dir, source]);
            Check(Edges(raw).SequenceEqual([2, 2, 7, 7]), "summer cache");
            bool rejected = false;
            try { Graph.Run(["--winter", "--resume", "--out", dir, source]); }
            catch (InvalidDataException) { rejected = true; }
            Check(rejected, "refuse cache from another season");
            Graph.Run(["--winter", "--out", dir, source]);
            Check(Edges(raw).SequenceEqual([5, 5, 6, 6, 7, 7]), "winter directions");
            rejected = false;
            try { Graph.Run(["--winter", "--no-winter", "--out", dir, source]); }
            catch (ArgumentException) { rejected = true; }
            Check(rejected, "conflicting options");
            string manifest = Path.Combine(dir, "input.tsv"), output = Path.Combine(dir, "masks.tsv");
            File.WriteAllText(manifest, $"network\tfile\nexample\t{source}\n");
            SeasonScan.Run([manifest, output]);
            Check(File.ReadAllLines(output).SequenceEqual(["network\tsummer\twinter", "example\t6\t7"]), "scan masks");
            SeasonScan.Run([manifest, output, "--rebuild", "example"]);
            Check(File.ReadAllLines(output)[1] == "example\t7\t7", "rebuild mask");
        }
        finally { tmp.Delete(true); }
    }
}
