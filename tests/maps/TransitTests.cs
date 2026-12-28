using System.Text;
using Tags = System.Collections.Generic.Dictionary<string,string>;

namespace Maps;

internal static class TransitTests
{
    static void Check(bool ok, string why)
    {
        if (!ok) throw new InvalidDataException("TRN1: " + why);
    }

    static Tags Route(string name, string service = "commuter") => new()
    {
        ["type"]="route", ["route"]="train", ["public_transport:version"]="2",
        ["service"]=service, ["name"]=name, ["ref"]="Тест"
    };

    public static void Run()
    {
        Check(Transit.Kind(Route("Пригородный электропоезд", "regional")) == 2, "electric regional");
        Check(Transit.Kind(Route("Региональный поезд", "regional")) == 0, "generic regional");
        Check(Transit.Kind(Route("Пригородный дизель-электропоезд", "regional")) == 0, "diesel");
        Check(Transit.Kind(Route("Электропоезд", "long_distance")) == 0, "long distance");
        Check(Transit.Seconds("05:01") == 18060 && Transit.Seconds("01:02:03") == 3723 &&
              Transit.Seconds("27") == 1620 && Transit.Seconds("01:60") == 0, "OSM duration");
        var tmp = Directory.CreateTempSubdirectory("gps-transit-");
        try
        {
            string dir = tmp.FullName, src = Path.Combine(dir, "train.osm.pbf");
            string output = Path.Combine(dir, "transit.bin"), map = Path.Combine(dir, "map.bin");
            var grid = new Projection(55, 37);
            using (var b = new BinaryWriter(File.Create(map)))
            {
                b.Write("WLD1"u8); b.Write(1); b.Write(grid.Lat); b.Write(grid.Lon); b.Write(grid.Scale);
                b.Write(new byte[80]);
            }
            OsmNode Stop(int id, string name, double lon) => new(id, 55, lon,
                new() { ["public_transport"]="stop_position", ["railway"]="stop", ["name"]=name });
            var nodes = new OsmNode[]
            {
                Stop(1,"Север",37), Stop(2,"Центр",37.02), Stop(3,"Юг",37.04),
                new(4,55.001,37.001,new() { ["railway"]="subway_entrance" }),
                new(5,55.0001,37.0,new() { ["entrance"]="yes", ["access"]="private" }),
                new(6,55.006,37.01,new()),
                Stop(7,"Конец",37.06)
            };
            nodes[1].Tags["bicycle"]="no";
            var p = nodes.Select(n => new OsmPoint(n.Id, n.Lat, n.Lon)).ToArray();
            OsmWay[] ways =
            [
                new(10,[p[1],p[5],p[0]],new() { ["railway"]="rail" }),
                new(11,[p[1],p[2]],new() { ["railway"]="rail" })
            ];
            OsmMember[] order = [new(1,'n',"stop_entry_only"), new(99,'w',"platform_entry_only"),
                new(2,'n',"stop"), new(3,'n',"stop_exit_only"), new(10,'w',""), new(11,'w',"")];
            var tags = Route("Пригородный электропоезд");
            tags["duration"]="6";
            var metro = new Tags(tags) { ["route"]="subway", ["ref"]="5", ["fee"]="no" };
            var mcd = new Tags(tags) { ["name"]="МЦД-1 тест", ["network"]="МЦД",
                ["operator"]="АО «ЦППК»", ["ref"]="D1" };
            var noBike = new Tags(mcd) { ["bicycle"]="no" };
            var explicitBike = new Tags(tags) { ["bicycle"]="yes" };
            OsmRelation[] rel =
            [
                new(20,[new(1,'n',"stop"),new(4,'n',""),new(5,'n',"entrance")],
                    new() { ["public_transport"]="stop_area" }),
                new(21,order,tags), new(22,order,metro), new(23,order,mcd), new(24,order,noBike),
                new(25,[new(1,'n',"stop"),new(2,'n',"stop"),new(999,'n',"stop"),
                        new(3,'n',"stop"),new(7,'n',"stop")],explicitBike),
                new(26,[new(3,'n',"stop"),new(7,'n',"stop"),new(3,'n',"stop")],tags),
                new(27,order,Route("Поезд дальнего следования"))
            ];
            TestPbf.Write(src, nodes, ways, rel);
            Transit.Run([map, output, src]);
            var bytes = File.ReadAllBytes(output);
            Check(bytes.AsSpan().StartsWith("TRN1"u8), "magic");
            int Word(int pos) => BitConverter.ToInt32(bytes,pos);
            int Short(int pos) => BitConverter.ToUInt16(bytes,pos);
            int ns = Word(8), nl = Word(12), nc = Word(16);
            Check(Word(4) == 1 && ns == 4 && nl == 7 && nc == 19, "directional lines and fragments");
            int line = 24 + ns*12, call = line + nl*16, strings = call + nc*12;
            string Text(int field)
            {
                int start = strings + Word(field);
                return Encoding.UTF8.GetString(bytes, start, Array.IndexOf(bytes,(byte)0,start)-start);
            }
            Check(strings + Word(20) == bytes.Length && Text(32) == "Север" && Text(line+8) == "Тест", "strings");
            Check((Word(24),Word(28)) == grid.Project(55.001,37.001), "public station entrance");
            Check(Word(line) == 0 && Short(line+4) == 3 && bytes[line+6] == 2 && bytes[line+7] == 6 &&
                  Word(line+12) == 21, "train without implicit bike access");
            Check(bytes[line+22] == 1 && bytes[line+23] == 4, "free metro");
            Check(bytes[line+39] == 7 && bytes[line+55] == 6, "MCD explicit restriction takes priority");
            Check(Word(line+64+12) == 25 && Word(line+80+12) == 25 && Short(line+64+4) == 2 &&
                  Short(line+80+4) == 2 && bytes[line+64+7] == 3, "missing stop splits service");
            Check((bytes[line+96+7] & 8) != 0, "loop");
            Check(Short(call) == 0 && Short(call+2) == 1 && Short(call+12) == 1 && Short(call+14) == 7 &&
                  Short(call+24) == 2 && Short(call+26) == 2, "ordered stop permissions");
            Check(Word(call+4) > 1800 && Word(call+16) is > 1200 and < 1300, "connected curved track");
            Check(Word(call+8)+Word(call+20) == 360 && Word(call+28) == 0 && Word(call+32) == 0, "time and terminus");
            Check(Transit.Build([src,src],grid,output) && bytes.SequenceEqual(File.ReadAllBytes(output)), "overlap");
            TestPbf.Write(src, nodes, ways, [rel[^1]]);
            string empty = Path.Combine(dir, "empty.bin");
            Check(!Transit.Build([src],grid,empty) && !File.Exists(empty), "no rail service");
            Surface(src, grid, output);
        }
        finally { tmp.Delete(true); }
    }

    static void Surface(string src, Projection grid, string output)
    {
        Tags Line(string route) => new()
        {
            ["type"]="route", ["route"]=route, ["public_transport:version"]="2",
            ["ref"]="7", ["bicycle"]="yes", ["duration"]="8"
        };
        var closed = Line("bus");
        closed["access"]="private";
        var school = Line("bus");
        school["service"]="school";
        Check(Transit.Kind(closed) == 0 && Transit.Kind(school) == 0, "restricted services");
        OsmNode[] nodes =
        [
            new(1,55,37,new() { ["public_transport"]="stop_position" }),
            new(2,55.0001,37,new() { ["highway"]="bus_stop", ["name"]="Рынок" }),
            new(3,55,37.01,new() { ["public_transport"]="stop_position", ["name"]="Парк" }),
            new(4,55.0001,37.01,new()), new(5,55.0001,37.0101,new()),
            new(6,55,37.02,new() { ["public_transport"]="platform" }),
            new(7,55.0001,37.02,new() { ["public_transport"]="platform" }),
            new(8,55.004,37.005,new()),
            new(9,55,37.03,new() { ["highway"]="bus_stop", ["name"]="Депо", ["access"]="no" })
        ];
        var p = nodes.Select(n => new OsmPoint(n.Id, n.Lat, n.Lon)).ToArray();
        OsmWay[] ways =
        [
            new(2,[p[3],p[4]],new() { ["public_transport"]="platform" }),
            new(11,[p[0],p[7],p[2]],new() { ["highway"]="primary" })
        ];
        OsmRelation[] rel =
        [
            new(20,[new(6,'n',"platform"),new(7,'n',"platform")],
                new() { ["public_transport"]="stop_area", ["name"]="Школа" }),
            new(21,[new(1,'n',"stop"),new(2,'n',"platform_entry_only"),
                new(3,'n',"stop"),new(2,'w',"platform"),new(6,'n',"platform_exit_only"),
                new(11,'w',"")],Line("bus")),
            new(22,[new(7,'n',"platform"),new(2,'n',"platform"),new(1,'n',"stop_exit_only")],Line("tram")),
            new(23,[new(6,'n',"platform"),new(2,'n',"platform")],Line("trolleybus")),
            new(24,[new(2,'n',"platform"),new(9,'n',"platform"),new(6,'n',"platform")],Line("bus")),
            new(25,[new(2,'n',"platform"),new(1,'n',"stop_exit_only"),new(9,'n',"platform")],closed)
        ];
        TestPbf.Write(src, nodes, ways, rel);
        Check(Transit.Build([src], grid, output), "surface services");
        var bytes=File.ReadAllBytes(output);
        int Word(int at) => BitConverter.ToInt32(bytes, at);
        int Short(int at) => BitConverter.ToUInt16(bytes, at);
        Check(Word(8)==4 && Word(12)==3 && Word(16)==7, "paired positions, distinct sides, no closed stop");
        int line=24+4*12, call=line+3*16, strings=call+7*12;
        Check((Word(24),Word(28)) == grid.Project(55.0001,37), "board at platform");
        Check((Word(36),Word(40)) == grid.Project(55.0001,37.01) ||
              (Word(36),Word(40)) == grid.Project(55.0001,37.0101), "way platform preserves node namespace");
        int name=strings+Word(24+2*12+8);
        Check(Encoding.UTF8.GetString(bytes,name,Array.IndexOf(bytes,(byte)0,name)-name)=="Школа",
              "stop area name");
        Check(bytes[line+6]==3 && bytes[line+22]==4 && bytes[line+38]==5, "surface modes");
        Check((bytes[line+7]&1)==0 && (bytes[line+23]&1)==0 && (bytes[line+39]&1)==0, "foot only");
        Check(Short(call+2)==5 && Short(call+14)==7 && Short(call+26)==6, "platform access roles");
        Check(Short(call+36)==3 && Short(call+60)==2, "opposite platforms sharing a stop_area stay separate");
        Check(Short(call+48)==0 && Short(call+50)==6, "reversed stop/platform pair");
        Check(Word(call+4)>1000 && Word(call+8)+Word(call+20)==480, "road geometry and duration");
        Check(Transit.Build([src,src],grid,output) && bytes.SequenceEqual(File.ReadAllBytes(output)),
              "surface overlaps");

        Tags old = new() { ["type"]="route", ["route"]="bus", ["ref"]="46" };
        Tags direct = new(old) { ["public_transport:version"]="1", ["from"]="Рынок", ["to"]="Школа" };
        OsmMember start=new(2,'n',"stop"), middle=new(3,'n',"stop"), end=new(6,'n',"platform");
        OsmMember wayA=new(11,'w',""), wayB=new(12,'w',"");
        TestPbf.Write(src, nodes, [.. ways, new(12,[p[5],p[2]],new() { ["highway"]="residential" })],
        [
            rel[0],
            new(31,[start,middle,end,wayA,wayB],old),
            new(32,[start,end,middle,wayA,wayB],direct),
            new(33,[start,end],direct),
            new(34,[start,middle,end,new(7,'n',"backward:stop"),wayA,wayB],direct),
            new(35,[start,end],old),
            new(36,[end,start],direct)
        ]);
        Check(Transit.Build([src],grid,output),"legacy surface trips");
        bytes=File.ReadAllBytes(output);
        line=24+Word(8)*12;
        Check(Word(12)==2 && Word(16)==5 && Word(line+12)==31 && Word(line+28)==33,
              "legacy sequence follows ordered ways or has from/to, reversed or mixed stops rejected");

        nodes[2].Tags.Remove("name");
        TestPbf.Write(src, nodes, [.. ways,new(12,[p[5],p[2]],new(){ ["highway"]="residential" })],
        [
            rel[0],
            new(41,[new(1,'n',"stop"),new(2,'n',"platform"),middle,end,wayA,wayB],Line("bus")),
            new(42,[start,new(99,'n',"stop"),end],Line("bus")),
            new(43,[start,new(9,'n',"platform"),end],Line("bus"))
        ]);
        Check(Transit.Build([src],grid,output),"unnamed intermediate stop");
        bytes=File.ReadAllBytes(output);
        line=24+Word(8)*12;
        call=line+16;
        Check(Word(8)==2 && Word(12)==1 && Word(16)==2 && Word(line+12)==41,
              "only the known, open intermediate stop allows through travel");
        Check(Word(call+4)>1600 && Word(call+8)==480,
              "hidden stop contributes both detour length and travel time");
    }
}
