using Pt = (int X,int Y);
using static Maps.Addresses;

namespace Maps;

internal static class HighwayAddresses
{
    internal static readonly Dictionary<string,string> Regions = new()
    {
        ["moscow"] = "Московская область", ["ryazan"] = "Рязанская область",
        ["mordovia"] = "Мордовия", ["penza"] = "Пензенская область",
        ["ulyanovsk"] = "Ульяновская область", ["samara"] = "Самарская область"
    };
    internal static readonly Projection Grid = new(54.4,43.5);
    internal const int Half = 786432;

    internal static Pt Reproject(Projection p, Projection destination, int x, int y)
    {
        int u = checked((int)Math.Round((p.Lon - destination.Lon + x/p.Scale) * destination.Scale));
        int v = checked((int)Math.Round((destination.Lat - p.Lat)*111320 + y));
        if (u < -Half || u >= Half || v < -Half || v >= Half)
            throw new InvalidDataException("Address outside the M5 map");
        return (u,v);
    }

    // Moscow already has an ADR2 directory. Keep all string and page offsets,
    // updating only the projection and point coordinates.
    internal static void ReprojectMoscow(string source,string target)
    {
        byte[] raw = File.ReadAllBytes(source);
        using var buffer = new MemoryStream(raw);
        using var input = new BinaryReader(buffer);
        using var output = new BinaryWriter(buffer);
        if (!input.ReadBytes(4).AsSpan().SequenceEqual("ADR2"u8)) throw new InvalidDataException("Expected ADR2");
        int count = input.ReadInt32(), houses = input.ReadInt32(), names = input.ReadInt32();
        var original = ReadProjection(input);
        int size = input.ReadInt32();
        long start = 56 + 12L*(count+1L) + names;
        if (count is <= 0 or > 200000 || houses < 0 || names < 0 || size < 0 ||
            start+size != raw.Length || original.Scale <= 0)
            throw new InvalidDataException($"Invalid Moscow ADR2 file {source}");
        buffer.Position = 16;
        WriteProjection(output,Grid);

        void ConvertPoint()
        {
            var point = Reproject(original,Grid,input.ReadInt32(),input.ReadInt32());
            buffer.Position -= 8;
            output.Write(point.X);
            output.Write(point.Y);
        }

        long offset = start, total = 0;
        for (int i = 0; i < count; i++)
        {
            buffer.Position = 56 + i*12 + 8;
            if (start + input.ReadInt32() != offset) throw new InvalidDataException("Incorrect address page offset");
            buffer.Position = offset;
            ConvertPoint();
            int n = input.ReadInt32(), bytes = input.ReadInt32();
            if (n < 0 || bytes < 0 || buffer.Position + 12L*n + bytes > raw.Length)
                throw new InvalidDataException("Invalid Moscow ADR2 address count or page size");
            for (int j = 0; j < n; j++)
            {
                buffer.Position += 4;
                ConvertPoint();
            }
            offset = buffer.Position + bytes;
            total += n;
        }
        if (total != houses || offset != raw.Length)
            throw new InvalidDataException("Moscow ADR2 page totals do not match");
        Save(target,file => file.Write(raw));
        Console.WriteLine($"{target}: {count} streets, {total} houses, reprojected from {source}");
    }

    public static void Run(string[] args)
    {
        string pbf = "data/osm", work = "build/m5/addresses", maps = "build/m5/data/maps";
        string moscow = null;
        bool fromPbf = false;
        var regions = new List<string>();
        for (int i = 0; i < args.Length; i++)
        {
            switch (args[i])
            {
                case "--pbf-dir": pbf = args[++i]; break;
                case "--work": work = args[++i]; break;
                case "--out": maps = args[++i]; break;
                case "--moscow-index": moscow = args[++i]; break;
                case "--from-pbf": fromPbf = true; break;
                case "--regions":
                    if (i+1 == args.Length || args[i+1].StartsWith('-')) throw new ArgumentException("Expected region names");
                    while (i+1 < args.Length && !args[i+1].StartsWith('-'))
                    {
                        string slug = args[++i];
                        if (!Regions.ContainsKey(slug)) throw new ArgumentException($"Unknown region {slug}");
                        regions.Add(slug);
                    }
                    break;
                default: throw new ArgumentException($"Unknown argument {args[i]}");
            }
        }
        if (regions.Count == 0) regions.AddRange(Regions.Keys);
        foreach (string slug in regions)
        {
            string target = Path.Combine(maps, slug, "addresses.bin");
            var inputs = new List<string> { Path.Combine(pbf,slug+".osm.pbf") };
            if (slug == "moscow") inputs.Add(Path.Combine(pbf,"moscow_oblast.osm.pbf"));
            if (slug == "moscow" && !fromPbf)
            {
                // Use the regional grid for reproducible pages. The compatibility
                // fixture can predate the current address rules.
                if (moscow == null)
                {
                    moscow = Path.Combine(work,"moscow.bin");
                    RegionAddresses.BuildMoscow(inputs.ToArray(),moscow,Path.Combine(work,"moscow-regional.adrcache"));
                }
                ReprojectMoscow(moscow,target);
                continue;
            }
            if (!RegionAddresses.Compile(inputs.ToArray(),Grid,Half,Regions[slug],null,target,null,
                    Path.Combine(work,slug+".adrcache")))
                throw new InvalidDataException($"Empty regional address index: {slug}");
        }
    }
}
