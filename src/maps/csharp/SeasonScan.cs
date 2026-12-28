namespace Maps;

// For upgrading a legacy collection where ordinary graphs included all roads.
// The two masks identify which profiles differ from the unfiltered snapshot.
internal static class SeasonScan
{
    readonly record struct Sample(long Id, int Summer, int Winter, bool Cold, bool Warm, bool Ferry,
                                 bool Highway, bool Conditional);

    static (int Summer, int Winter) Scan(string file, List<Sample> samples)
    {
        int summer = 0, winter = 0;
        Osm.Read(file, locations: false, node: point =>
        {
            var tags = point.Tags;
            if (!SeasonRoads.HasConditional(tags)) return;
            int prior = Profiles.NodeAccess(tags);
            summer |= prior ^ SeasonRoads.NodeAccess(tags, RoadSeason.Summer);
            winter |= prior ^ SeasonRoads.NodeAccess(tags, RoadSeason.Winter);
        }, way: way =>
        {
            var tags = way.Tags;
            if (!SeasonRoads.MayChange(tags)) return;
            var (f, b) = Profiles.Directions(tags);
            var (fs, bs) = SeasonRoads.Directions(tags, RoadSeason.Summer, out _);
            var (fw, bw) = SeasonRoads.Directions(tags, RoadSeason.Winter, out _);
            summer |= (f ^ fs) | (b ^ bs);
            winter |= (f ^ fw) | (b ^ bw);
            bool cold = SeasonRoads.WinterOnly(tags), warm = SeasonRoads.SummerOnly(tags);
            if (cold || warm || fs != fw || bs != bw)
                samples.Add(new(way.Id, fs | bs, fw | bw, cold, warm,
                    tags.GetValueOrDefault("route") == "ferry", tags.ContainsKey("highway"),
                    tags.GetValueOrDefault("access") == "no" && tags.ContainsKey("access:conditional")));
        });
        return (summer, winter);
    }

    static void Summarize(IEnumerable<Sample> samples)
    {
        Console.WriteLine("OSM ways\toccurrences\tdistinct IDs\tcar\tfoot\tbike");
        void Count(string title, Func<Sample,bool> include, bool winter = true)
        {
            var matches = samples.Where(include).ToArray();
            var masks = matches.DistinctBy(x => x.Id).Select(x => winter ? x.Winter : x.Summer).ToArray();
            int Mode(int profile) => masks.Count(m => (m & profile) != 0);
            Console.WriteLine($"{title}\t{matches.Length}\t{masks.Length}\t{Mode(Profiles.Car)}\t{Mode(Profiles.Foot)}\t{Mode(Profiles.Bike)}");
        }
        Count("winter tags", x => x.Cold);
        Count("winter conditional closure", x => x.Cold && x.Conditional);
        Count("winter ferry", x => x.Cold && x.Ferry);
        Count("winter ferry without highway", x => x.Cold && x.Ferry && !x.Highway);
        Count("winter only, permitted", x => x.Winter != 0 && x.Summer == 0);
        Count("summer tags", x => x.Warm, false);
        Count("summer only, permitted", x => x.Summer != 0 && x.Winter == 0, false);
    }

    internal static void Run(string[] args)
    {
        if (args.Length != 2 && !(args.Length == 4 && args[2] == "--rebuild"))
            throw new ArgumentException("season_scan MANIFEST.tsv MASKS.tsv [--rebuild NETWORK1,NETWORK2,...]");
        string output = Path.GetFullPath(args[1]);
        var rebuild = args.Length == 4
            ? args[3].Split(',', StringSplitOptions.TrimEntries).ToHashSet()
            : new HashSet<string>();
        var rows = File.ReadAllLines(args[0]);
        if (rows.Length < 2 || rows[0] != "network\tfile")
            throw new InvalidDataException("Expected a network/file manifest.");
        var inputs = rows.Skip(1).Select(line => line.Split('\t')).ToArray();
        if (inputs.Any(a => a.Length != 2 || a.Any(string.IsNullOrWhiteSpace))
            || !rebuild.IsSubsetOf(inputs.Select(a => a[0])))
            throw new InvalidDataException("Invalid source or unknown network.");
        if (inputs.Select(a => a[1]).Append(args[0]).Any(path =>
            Path.GetFullPath(path).Equals(output, StringComparison.OrdinalIgnoreCase)))
            throw new ArgumentException("Choose a separate output file.");
        var networks = inputs.GroupBy(a => a[0]).OrderByDescending(g => g.Key == "m5")
            .ThenBy(g => g.Key, StringComparer.Ordinal).ToArray();
        var lines = new string[networks.Length];
        var samples = new List<Sample>[networks.Length];
        Parallel.For(0, networks.Length, new ParallelOptions { MaxDegreeOfParallelism = 6 }, index =>
        {
            var network = networks[index];
            var observations = samples[index] = new();
            int summer = 0, winter = 0;
            foreach (var row in network)
            {
                var (s, w) = Scan(row[1], observations);
                summer |= s;
                winter |= w;
            }
            if (rebuild.Contains(network.Key)) summer = winter = Profiles.All;
            Console.WriteLine($"{network.Key}: {summer}/{winter}");
            if ((summer | winter) != 0) lines[index] = $"{network.Key}\t{summer}\t{winter}";
        });
        Summarize(samples.SelectMany(group => group));
        Directory.CreateDirectory(Path.GetDirectoryName(output));
        File.WriteAllLines(output, lines.Where(s => s != null).Prepend("network\tsummer\twinter"));
    }
}
