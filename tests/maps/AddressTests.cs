using System.Text;
using Pt = (int X,int Y);
using static Maps.Addresses;

namespace Maps;

internal static class AddressTests
{
    static void Check(bool condition,string context)
    {
        if (!condition) throw new InvalidDataException($"Address test failed: {context}");
    }

    static void RegionalVariants()
    {
        var temp = Directory.CreateTempSubdirectory("adr2-");
        try
        {
            string left = Path.Combine(temp.FullName,"west.pbf"), right = Path.Combine(temp.FullName,"east.pbf");
            string target = Path.Combine(temp.FullName,"addresses.bin"), cache = target+".adrcache";
            var grid = new Projection(55.65,37.6);
            OsmNode House(int id,int x,string number,bool building = true)
            {
                var tags = new Dictionary<string,string> {
                    ["addr:street"]="Южная улица", ["addr:city"]="Чехов-8", ["addr:housenumber"]=number
                };
                if (building) tags["building"]="house";
                return new(id,grid.Lat,grid.Lon+x/grid.Scale,tags);
            }
            var shared = House(1,30,"6");
            TestPbf.Write(left,[shared,House(2,31,"6"),House(3,30,"6А")],[]);
            TestPbf.Write(right,[shared,House(4,1,"6",false),House(5,30,"6",false)],[]);
            void Compile(string[] inputs,bool repack=false) =>
                Check(RegionAddresses.Compile(inputs,grid,196608,"Москва",null,target,null,cache,repack:repack),
                    "regional build");
            Compile([left,right]);
            byte[] data = File.ReadAllBytes(target);
            int Int(int p) => BitConverter.ToInt32(data,p);
            Check(Int(4)==1 && Int(8)==4 && Int(48)==4,"only identical number and point collapse");
            int page = 56+24+Int(12);
            Check(Int(page+8)==4,"ADR2 page size");
            int first = page+16, pool = first+4*12;
            var actual = new List<(string,Pt)>();
            for (int p=first;p<pool;p+=12)
            {
                int offset = pool+Int(p);
                actual.Add((Encoding.UTF8.GetString(data,offset,Array.IndexOf(data,(byte)0,offset)-offset),
                    (Int(p+4),Int(p+8))));
            }
            Check(actual.SequenceEqual([("6",(30,0)),("6",(31,0)),("6",(1,0)),("6А",(30,0))]),
                "nearby buildings, standalone node, shared PBF and different numbers at one point");
            Compile([],true);
            Check(File.ReadAllBytes(target).SequenceEqual(data),"ADR2 repack preserves variants");
            Compile([right,left]);
            Check(File.ReadAllBytes(target).SequenceEqual(data),"stable order for overlapping extracts");
        }
        finally { temp.Delete(true); }
    }

    static void BuildingVariants()
    {
        var grid = new Projection(0,0,100000);
        OsmPoint[] Square(int lo,int hi) => new[] { (lo,lo),(hi,lo),(hi,hi),(lo,hi),(lo,lo) }
            .Select(p => new OsmPoint(1,-p.Item2/111320d,p.Item1/grid.Scale)).ToArray();
        var area = new OsmArea(1,false,[new OsmPolygon(Square(0,100),[Square(40,60)])],new());
        var rows = new List<(string Number,string Town,Pt Point)> {
            ("7","А",(30,30)), ("7","А",(10,10)), ("7","А",(50,50)), ("7","А",(101,50)),
            ("7","А",(0,15)), ("8","А",(12,12)), ("7","Б",(15,15)), ("7","А",(31,30)),
            ("7","А",(21,21)), ("7","Б",(30,30))
        };
        var footprints = new AddressBuildings();
        footprints.Add(0,new() { ["building"]="yes" },grid,null,area);
        for (int i=1;i<rows.Count;++i)
        {
            var tags = new Dictionary<string,string> { ["shop"]="books" };
            if (i==7) tags["building"]="retail";
            if (i==8) tags.Clear();
            footprints.Add(i,tags,grid,null,null);
        }
        footprints.Merge(rows,r => ("Улица",r.Number,r.Town,r.Point),r => r.Town=="А");
        Check(rows.Select(r => r.Point).SequenceEqual([(30,30),(50,50),(101,50),(0,15),(12,12),(15,15),(31,30),(21,21)]),
            "only POIs strictly inside the matching building merge, respecting holes and independent addresses");
    }

    public static void Run()
    {
        foreach (var (source,expected) in new Dictionary<string,string>
        {
            ["41B"]="41В", ["12а стр.1"]="12А с1", ["33 c5"]="33 с5",
            ["44 к.3"]="44 к3", ["40/4А"]="40/4А", ["52А, 1 этаж"]="52А",
            ["12 блок1"]="12 блок1", ["вл61 с1"]="вл61 с1", ["20, 93"]=""
        })
            Check(Number(source) == expected,source);

        string[] numbers = ["1","1А","2","3","10","10 с2","10 с12"];
        string[] streets = ["улица Автостроителей","бульвар Будённого","улица Ленина","Московский проспект"];
        Check(numbers.Reverse().OrderBy(Fold,Natural).SequenceEqual(numbers),"number order");
        Check(streets.Reverse().OrderBy(StreetKey,StreetOrder).SequenceEqual(streets),"street order");

        List<Pt[]> rings =
        [
            [(0,0),(100,0),(100,100),(0,100),(0,0)],
            [(50,50),(60,50),(60,60),(50,60),(50,50)]
        ];
        var boundary = new AddressBoundary(rings);
        Check(boundary.Inside((20,20)) && !boundary.Inside((55,55)) && !boundary.Inside((105,50)),"interior hole");
        Check(!boundary.Inside((50,55),true) && !boundary.Inside((0,10),true),"strict boundaries");
        Check(Centroid(rings[1]).Point == (55,55) && Centroid(rings[1].Reverse().ToArray()).Point == (55,55),"centroid");
        Check(StreetCenter([((90,20),(20,20)),((10,20),(20,20))]) == (50,20),"weighted center");

        var index = Prepare(rings,[("улица Ленина",(10,20),(90,20)),("улица Фрунзе",(10,30),(90,30))],
            [("Ленина","12",(30,21),false),("улица Ленина","12",(40,22),true),
             ("Ленина","12",(40,22),true),("улица Ленина","12",(39,22),true),
             ("Ленина улица","5",(10,21),true),("Ленина","10",(51,52),true),("Новая улица","1",(70,90),true)]);
        Check(index.Count == 3 && index[0].Name == "улица Ленина" && index[0].Point == (50,20) &&
            index[0].Houses.SequenceEqual([("5",(10,21)),("12",(39,22)),("12",(40,22)),("12",(30,21))]),
            "aliases, duplicate and distinct house targets");
        Check(index[1].Name == "Новая улица" && index[1].Point == (70,90) &&
            index[1].Houses.SequenceEqual([("1",(70,90))]),"house-only street");
        Check(index[2].Name == "улица Фрунзе" && index[2].Point == (50,30) && index[2].Houses.Count == 0,"empty street");

        var projection = new Projection(53.536,49.41,66000);
        byte[] raw = Pack([new("улица Ленина",(1,-3),[("1А",(3,5))]),new("улица Фрунзе",(5,7),[("1А",(4,-1))])],projection);
        using var r = new BinaryReader(new MemoryStream(raw));
        Check(r.ReadBytes(4).AsSpan().SequenceEqual("ADR1"u8) && r.ReadInt32() == 2 && r.ReadInt32() == 2,"ADR1 header");
        int length = r.ReadInt32();
        Check(ReadProjection(r) == projection && raw.Length == 92+length,"projection, length");
        Check(r.ReadInt32() == 0 && r.ReadInt32() == 0 && r.ReadInt16() == 1 && r.ReadInt16() == -3,"street");
        r.BaseStream.Position = 64;
        Check(r.ReadInt32() == 0 && r.ReadInt32() == 2 && r.ReadInt32() == 0,"sentinel street");
        int offset = r.ReadInt32();
        Check(r.ReadInt16() == 3 && r.ReadInt16() == 5 && r.ReadInt32() == offset &&
            r.ReadInt16() == 4 && r.ReadInt16() == -1,"houses");
        Check(Encoding.UTF8.GetString(raw.AsSpan(92+offset)).Split('\0')[0] == "1А","interned number");

        foreach (string invalid in new[] { "", "bad\0street", new string('а',128) })
        {
            bool rejected = false;
            try { Pack([new(invalid,(0,0),[])],projection); }
            catch (InvalidDataException) { rejected = true; }
            Check(rejected,"invalid text");
        }

        var cities = new AddressPoints([new("Город",(0,0)),new("Другой",(15000,0))]);
        var groups = RegionAddresses.Districts([new("1",(-20,0),true),new("2",(10,10),true),
            new("1",(16000,0),true)],"Ленина","Город",cities).ToList();
        Check(groups.Count == 2 && groups[0].Label == "Город" && groups[1].Label == "Город (Другой, В 1 км)",
            "distant namesakes");
        RegionalVariants();
        BuildingVariants();
        Console.WriteLine("Address tests passed.");
    }
}
