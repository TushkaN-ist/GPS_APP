using System.Security.Cryptography;
using System.Text;
using System.Xml.Linq;

namespace Maps;

// An ordinary second PBF is not an update. Graph.Stitch deliberately keeps
// longer versions at extract boundaries. These shorter, newer lines must
// replace the old ones before the routing pass sees them.
internal static class UpdateWays
{
    const string BaseHash = "E0680E820C747819147EAF8088E019E1B7C4317CF0ED85FA510BD1CACD5DC2FB";
    const string PatchHash = "CC77E695367FBD79C5ECA5EA1BAC20217572FD529C862DE7E2094C02C9DBE0AC";

    public static void Run(string[] args)
    {
        if (args.Length != 3) throw new ArgumentException("update_ways BASE.osm.pbf PATCH.osc OUTPUT.osm.pbf");
        string source = Path.GetFullPath(args[0]), patch = Path.GetFullPath(args[1]), target = Path.GetFullPath(args[2]);
        if (string.Equals(source,target,StringComparison.OrdinalIgnoreCase) ||
            string.Equals(patch,target,StringComparison.OrdinalIgnoreCase))
            throw new ArgumentException("Use a separate output PBF.");
        using var snapshot = File.OpenRead(source);
        if (Convert.ToHexString(SHA256.HashData(snapshot)) != BaseHash)
            throw new InvalidDataException("This update requires the Crimea PBF snapshot of 2026-12-17.");
        // A checkout with CRLF must produce the same result as one with LF.
        string xml = File.ReadAllText(patch).ReplaceLineEndings("\n");
        if (Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(xml))) != PatchHash)
            throw new InvalidDataException("Expected the four road ways in data/patches/crimea-a290-193770613.osc.");
        var changes = XDocument.Parse(xml).Descendants("way").Select(w => new OsmWay(
            (long)w.Attribute("id"),
            w.Elements("nd").Select(n => new OsmPoint((long)n.Attribute("ref"),0,0)).ToArray(),
            w.Elements("tag").ToDictionary(t => (string)t.Attribute("k"), t => (string)t.Attribute("v"))
        )).OrderBy(w => w.Id).ToArray();

        var required = changes.SelectMany(w => w.Nodes.Select(p => p.Id)).ToHashSet();
        var found = new HashSet<long>();
        var header = Osm.Header(source);
        // The source has no bounding box. Store the same bounds Export.Prepare
        // computed originally, so an automatic centre still matches map.bin.
        double west=180, east=-180, north=-90, south=90;
        Osm.Read(source, node: n => found.Add(n.Id), nodeIds: required, way: w =>
        {
            if (!w.Tags.ContainsKey("highway")) return;
            foreach (var p in w.Nodes)
                if (p.Valid)
                {
                    west=Math.Min(west,p.Lon); east=Math.Max(east,p.Lon);
                    south=Math.Min(south,p.Lat); north=Math.Max(north,p.Lat);
                }
        });
        if (!found.SetEquals(required)) throw new InvalidDataException("Missing OSM nodes in road update.");
        if (!header.HasBounds) header = new(header.Timestamp,west,east,south,north);
        Directory.CreateDirectory(Path.GetDirectoryName(target));
        string tmp = target + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try
        {
            Merge(source,tmp,header,changes);
            File.Move(tmp,target,true);
        }
        finally { File.Delete(tmp); }
    }

    private static void Merge(string source, string target, PbfHeader header, OsmWay[] changes)
    {
        using var writer = new PbfWriter(target,header);
        int next=0, replaced=0, added=0;
        long last=0;
        void InsertBefore(long id)
        {
            while (next < changes.Length && changes[next].Id < id)
            {
                if (changes[next].Id != 1597414405) throw new InvalidDataException("Missing original OSM way");
                writer.Way(changes[next++]);
                added++;
            }
        }
        Osm.Read(source, locations:false, untaggedNodes:true, node:writer.Node, way:w =>
        {
            if (w.Id <= last) throw new InvalidDataException("Unsorted OSM way IDs");
            last=w.Id;
            InsertBefore(w.Id);
            if (next < changes.Length && changes[next].Id == w.Id)
            {
                writer.Way(changes[next++]);
                replaced++;
            }
            else writer.Way(w);
        }, relation:r =>
        {
            InsertBefore(long.MaxValue);
            writer.Relation(r);
        });
        InsertBefore(long.MaxValue);
        if (added != 1 || replaced != 3) throw new InvalidDataException("Unexpected OSM update counts");
        Console.WriteLine($"A-290 updated, {replaced} ways replaced, {added} inserted");
    }
}
