using System.IO.Compression;
using System.Text;

namespace Maps;

internal static class NamesTests
{
    private static void Check(bool ok)
    {
        if (!ok) throw new Exception("Street name test failed");
    }

    private static void Font()
    {
        using var font = new BinaryReader(File.OpenRead("assets/font_ui.bin"));
        int count = font.ReadUInt16();
        var glyphs = new HashSet<char>("Ёё©°");
        for (int i = 0; i < count; i++) glyphs.Add((char)font.ReadUInt16());
        for (char c = ' '; c <= '~'; c++) glyphs.Add(c);
        for (char c = 'А'; c <= 'я'; c++) glyphs.Add(c);
        for (int c = 0; c <= char.MaxValue; c++)
            Check(OsmNames.Supported((char)c) == glyphs.Contains((char)c));
    }

    private static void VerifySection(string path)
    {
        using var f = new BinaryReader(File.OpenRead(path));
        Check(f.ReadBytes(4).AsSpan().SequenceEqual("NAM1"u8));
        Check(f.ReadInt32() >= 4);
        Check(Encoding.ASCII.GetString(f.ReadBytes(16)).TrimEnd('\0') == "*");
        int offset = f.ReadInt32();
        Check(f.ReadInt32() > 0);
        int size = f.ReadInt32();
        Check(f.ReadInt32() == 1);
        f.BaseStream.Position = offset;
        using var zip = new ZLibStream(f.BaseStream, CompressionMode.Decompress);
        using var reader = new BinaryReader(zip);
        Check(reader.ReadInt32() == 0);
        Check(Encoding.UTF8.GetString(reader.ReadBytes(size - 4)) == "Caf-\0Café\0");
        Check(zip.ReadByte() == -1);
    }

    private static void ClippedLines(string input, string output)
    {
        // A road may enter the region after several out-of-extract nodes.
        // A gap in the middle must not create a straight shortcut.
        OsmPoint a = new(1,55,38), b = new(2,55,38.001), missing = new(99,0,0);
        var tags = new Dictionary<string, string> { ["highway"] = "trunk", ["name"] = "улица Ленина" };
        TestPbf.Write(input, [new(1,a.Lat,a.Lon,new()), new(2,b.Lat,b.Lon,new())],
            [new(10,[missing, new(100,0,0), a, a, b],tags), new(11,[a,missing,b],tags)]);
        RegionTiles.Build([input], [output], null, null);
        using var file = new BinaryReader(File.OpenRead(output));
        Check(file.ReadInt64() == 10 && file.ReadInt32() == 41 && file.ReadByte() == 12);
        int bytes = file.ReadByte();
        Check(file.ReadByte() == 1 && file.ReadInt32() == 2 && file.ReadInt32() == 2);
        Check(file.ReadDouble() == a.Lon && file.ReadDouble() == a.Lat);
        Check(file.ReadDouble() == b.Lon && file.ReadDouble() == b.Lat);
        Check(Encoding.UTF8.GetString(file.ReadBytes(bytes)) == "ул. Ленина");
        Check(file.BaseStream.Position == file.BaseStream.Length);
    }

    public static void Run()
    {
        Font();
        var tmp = Directory.CreateTempSubdirectory("gps-names-");
        string main = Path.Combine(tmp.FullName, "main.osm.pbf");
        string overlap = Path.Combine(tmp.FullName, "overlap.osm.pbf");
        string packed = Path.Combine(tmp.FullName, "tiles.nam");
        string geo = Path.Combine(tmp.FullName, "test.geo");
        try
        {
            OsmWay Street(long id, string en) => new(id, [new(1,55,38), new(2,55,38.001)], new()
            {
                ["name"] = "улица Ленина", ["highway"] = "secondary", ["name:en"] = en,
                ["name:de"] = "Leninstraße", ["name:en_GB"] = "Lenin Street",
                ["name:fr"] = "  Rue   Le\u0301nine   ", ["name:it"] = "One; Two"
            });
            OsmNode[] nodes =
            [
                new(1,55,38,new() { ["place"] = "city", ["name"] = "Москва", ["name:en"] = "Moscow",
                    ["name:ru"] = "Москва", ["name:ja"] = "モスクワ", ["name:old"] = "Old",
                    ["name:source"] = "Survey", ["name:en:pronunciation"] = "Pronunciation" }),
                new(2,55,38.001,new() { ["addr:street"] = "улица Пушкина", ["addr:street:en"] = "Pushkin Street",
                    ["addr:street:fr"] = "Rue Pouchkine" }),
                new(3,55,38,new() { ["addr:street"] = "улица Ленина", ["addr:street:en"] = "Building address" }),
                new(4,55,38,new() { ["name"] = "Кафе", ["name:en"] = "Coffee shop", ["amenity"] = "cafe" })
            ];
            TestPbf.Write(main, nodes, [Street(1,"Avenue"), Street(2,"Lenin Street"), Street(3,"Lenin Street")],
                [new(1, [], new() { ["type"] = "associatedStreet", ["name"] = "улица Гоголя", ["name:en"] = "Gogol Street" })]);
            TestPbf.Write(overlap, nodes[..2], [Street(1,"Avenue")]);
            var names = OsmNames.Extract([overlap, main]);
            var swapped = OsmNames.Extract([main, overlap]);
            Check(swapped.Count == names.Count && names.All(s => swapped[s.Key].Count == s.Value.Count &&
                s.Value.All(p => swapped[s.Key][p.Key] == p.Value)));
            Check(names.Keys.ToHashSet().SetEquals(["ru", "en", "fr", "de", "en-gb"]));
            var en = names["en"];
            Check(en.Count == 4 && en["Москва"] == "Moscow" && en["улица Ленина"] == "Lenin Street"
                && en["улица Пушкина"] == "Pushkin Street" && en["улица Гоголя"] == "Gogol Street");
            Check(names["fr"]["улица Ленина"] == "Rue Lénine" && names["de"]["улица Ленина"] == "Leninstraße");
            Check(names["en-gb"]["улица Ленина"] == "Lenin Street" && names["ru"]["Москва"] == "Москва");
            Check(OsmNames.Extract([]).Count == 0);

            var restore = new Dictionary<string, string>();
            foreach (string text in new[] { "Café", "Café", "Rué", "Ruè", "Rué" }) StreetNames.Restore(restore, text);
            StreetNames.Pack(packed, names, restore);
            VerifySection(packed);
            ClippedLines(main, geo);

            var road = new OsmWay(42,[new(1,55,38),new(2,55,38.001)],new()
            {
                ["highway"]="residential", ["name"]="Әлия көшесі", ["name:ru"]="улица Алии"
            });
            TestPbf.Write(main, nodes[..2], [road]);
            RegionTiles.Build([main],[geo],packed,null);
            byte[] duringExport = File.ReadAllBytes(packed);
            StreetNames.Run(["--restore","--out",packed,main]);
            Check(duringExport.SequenceEqual(File.ReadAllBytes(packed)));
            using var index=new BinaryReader(File.OpenRead(packed));
            Check(index.ReadBytes(4).AsSpan().SequenceEqual("NAM1"u8) && index.ReadInt32()>1);
            Check(index.ReadByte()=='*');
        }
        finally
        {
            File.Delete(main);
            File.Delete(overlap);
            File.Delete(packed);
            File.Delete(geo);
            tmp.Delete();
        }
    }
}
