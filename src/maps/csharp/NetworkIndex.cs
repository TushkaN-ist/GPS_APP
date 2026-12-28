namespace Maps;

// Transit and parking are shared by all profiles, seasons and M5 views.
// Always use the installed network's exact projection for an index rebuild.
internal static class NetworkIndex
{
    internal static void Run(string[] args, string name, string columns, Action<string[],Projection,string> build)
    {
        void Export(string map, string output, string[] files)
        {
            if (files.Append(map).Any(f => Path.GetFullPath(f).Equals(Path.GetFullPath(output), StringComparison.OrdinalIgnoreCase)))
                throw new ArgumentException($"Choose a separate {name} output.");
            using var r = new BinaryReader(File.OpenRead(map));
            if (r.BaseStream.Length != 112 || !r.ReadBytes(4).AsSpan().SequenceEqual("WLD1"u8) || r.ReadInt32() != 1)
                throw new InvalidDataException("Expected WLD1 projection: " + map);
            var grid = Addresses.ReadProjection(r);
            if (!(Math.Abs(grid.Lat) < 90 && Math.Abs(grid.Lon) <= 180 && grid.Scale > 0 && grid.Scale <= 111320))
                throw new InvalidDataException("Invalid WLD1 projection: " + map);
            build(files, grid, output);
        }

        if (args.Length < 3 || (args[0] == "--atlas" && args.Length != 4))
            throw new ArgumentException($"{name} MAP.bin OUTPUT.bin INPUT.osm.pbf ... | {name} --atlas MANIFEST.tsv GAME STAGE");
        if (args[0] != "--atlas") { Export(args[0], args[1], args[2..]); return; }
        var rows = File.ReadAllLines(args[1]);
        if (rows.Length < 2 || rows[0] != "network\tfile") throw new InvalidDataException("Invalid PBF manifest");
        var inputs = rows.Skip(1).Select(line => line.Split('\t')).ToArray();
        if (inputs.Any(a => a.Length != 2 || a.Any(string.IsNullOrWhiteSpace) ||
                a[0].Any(c => !char.IsAsciiLetterOrDigit(c) && c != '-' && c != '_')))
            throw new InvalidDataException("Invalid PBF source.");
        Console.WriteLine(columns);
        foreach (var network in inputs.GroupBy(a => a[0]).OrderByDescending(g => g.Key == "m5"))
        {
            string rel = network.Key == "m5" ? "links/m5" : "maps/" + network.Key;
            Export(Path.Combine(args[2], rel, "map.bin"), Path.Combine(args[3], rel, name + ".bin"),
                   network.Select(a => a[1]).ToArray());
        }
    }
}
