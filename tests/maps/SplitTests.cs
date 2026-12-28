namespace Maps;

internal static class SplitTests
{
    private static void Check(bool success, string message)
    {
        if (!success) throw new InvalidDataException(message);
    }

    public static void Run()
    {
        var root = Directory.CreateTempSubdirectory("GPS split ");
        try
        {
            string input = Path.Combine(root.FullName,"Чукотка.osm.pbf");
            string dest = Path.Combine(root.FullName,"parts");
            OsmPoint P(long id, double lon) => new(10000000000 + id,65.1234567,lon);
            OsmPoint[] points = [P(1,-180),P(2,-179.9),P(3,179.6),P(4,179.8),P(5,180)];
            OsmWay Road(long id, OsmPoint a, OsmPoint b) => new(id,[a,b],
                new() { ["highway"]="residential", ["name"]="Лесная улица", ["name:en"]="Forest Street" });
            var nodes = points.Select(p => new OsmNode(p.Id,p.Lat,p.Lon,
                p.Id == points[3].Id ? new() { ["barrier"]="gate" } : new())).ToArray();
            OsmWay[] ways =
            [
                Road(10,points[0],points[1]), Road(11,points[2],points[3]), Road(12,points[3],points[4]),
                Road(13,points[4],P(99,179.7)), // missing in the source
                Road(14,points[0],points[4]) // cannot be represented on one WLD1 sheet
            ];
            var turn = new OsmRelation(100,[new(11,'w',"from"), new(points[3].Id,'n',"via"), new(12,'w',"to")],
                new() { ["type"]="restriction", ["restriction"]="no_left_turn" });
            TestPbf.Write(input,nodes,ways,[turn]);
            Split.Run([input,dest,"--plan"]);
            Check(!Directory.Exists(dest),"Planning wrote output");
            Split.Run([input,dest]);
            var files = Directory.GetFiles(dest,"*.osm.pbf");
            Check(files.Length == 2,"Expected separate east and west maps");
            Check(File.ReadAllLines(Path.Combine(dest,"excluded-roads.tsv")).Length == 3,"Rejected ways");
            var seen = new HashSet<long>();
            foreach (string file in files)
            {
                var header = Osm.Header(file);
                Check(header.HasBounds && header.East-header.West < 1,"Invalid date line bounds");
                Osm.Read(file,way: w =>
                {
                    var original = ways.Single(item => item.Id == w.Id);
                    Check(seen.Add(w.Id) && w.Nodes.SequenceEqual(original.Nodes) &&
                          w.Tags.SequenceEqual(original.Tags),"Way ID, geometry or tags changed");
                });
            }
            Check(seen.SetEquals([10,11,12]),"Lost or unexpected way");

            // Neither endpoint is in the box. Keep the whole crossing way and
            // the adjoining road needed for the real turn restriction.
            string clip = Path.Combine(root.FullName,"clip");
            Split.Run([input,clip,"--box","179.65","65","179.7","65.2"]);
            var output = Directory.GetFiles(clip,"*.osm.pbf").Single();
            var kept = new List<OsmWay>();
            var restrictions = new List<OsmRelation>();
            var tagged = new List<OsmNode>();
            Osm.Read(output,node:tagged.Add,way:kept.Add,relation:restrictions.Add);
            Check(kept.Select(w => w.Id).SequenceEqual([11L,12L]) &&
                kept.All(w => w.Nodes.All(p => p.Valid)), "Clipped references");
            Check(tagged.Single().Tags["barrier"] == "gate","Node access tags");
            Check(restrictions.Single().Members.SequenceEqual(turn.Members),"Lost turn restriction");
            Check(Osm.Header(output).East == 180,"Header excludes full way");
        }
        finally { root.Delete(true); }
    }
}
