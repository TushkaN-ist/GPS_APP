using Tags = System.Collections.Generic.Dictionary<string,string>;

namespace Maps;

internal static class ParkingTests
{
    static void Check(bool ok,string reason)
    {
        if (!ok) throw new InvalidDataException("PRK1: "+reason);
    }

    static byte[] Descriptor(string folder)
    {
        byte[] data=File.ReadAllBytes(Path.Combine(folder,"map.bin"));
        Check(data.Length==112 && data.AsSpan().StartsWith("WLD1"u8) && BitConverter.ToUInt32(data,4)==1,folder);
        Check(Math.Abs(BitConverter.ToDouble(data,8))<90 && Math.Abs(BitConverter.ToDouble(data,16))<=180 &&
              BitConverter.ToDouble(data,24) is >0 and <=111320,folder+" invalid projection");
        return data;
    }

    static int[] Validate(string relative,string root,byte[] map)
    {
        using var r=new BinaryReader(File.OpenRead(Path.Combine(root,relative)));
        Check(r.ReadBytes(4).AsSpan().SequenceEqual("PRK1"u8),relative+" signature");
        uint count=r.ReadUInt32();
        Check(r.BaseStream.Length==32L+12L*count,relative+" length");
        Check(r.ReadBytes(24).AsSpan().SequenceEqual(map.AsSpan(8,24)),relative+" projection");
        int[] fees=[0,0,0];
        int px=int.MinValue,py=int.MinValue;
        for (int i=0;i<count;i++)
        {
            int x=r.ReadInt32(),y=r.ReadInt32();
            uint fee=r.ReadUInt32();
            if (fee>2 || x is < -786432 or >=786432 || y is < -786432 or >=786432 ||
                y<py || (y==py && x<=px))
                throw new InvalidDataException($"PRK1: {relative} invalid, duplicate or unsorted entry {i}");
            fees[fee]++;
            px=x; py=y;
        }
        return fees;
    }

    // Enumerate the actual installed descriptors to catch missing networks,
    // including the case where eight local views share a single M5 index.
    internal static void Report(string game,string stage,string output)
    {
        Check(Path.GetExtension(output).Equals(".tsv",StringComparison.OrdinalIgnoreCase),"expected output.tsv");
        var networks=new SortedDictionary<string,byte[]>(StringComparer.Ordinal);
        var folders=Directory.GetDirectories(Path.Combine(game,"maps"));
        Check(folders.Length>0,"empty map directory");
        foreach (var folder in folders)
        {
            var map=Descriptor(folder);
            int end=Array.IndexOf(map,(byte)0,80);
            Check(end>=80,folder+" missing terminator");
            string shared=System.Text.Encoding.ASCII.GetString(map,80,end-80);
            Check(shared.All(c=>char.IsAsciiLetterOrDigit(c) || c is '-' or '_'),folder+" invalid link");
            string rel=shared=="" ? "maps/"+Path.GetFileName(folder) : "links/"+shared;
            var owner=shared=="" ? map : Descriptor(Path.Combine(game,rel));
            Check(owner[80]==0 && owner.AsSpan(8,24).SequenceEqual(map.AsSpan(8,24)),folder+" link projection");
            networks[rel+"/parking.bin"]=owner;
        }
        var files=Directory.EnumerateFiles(stage,"parking.bin",SearchOption.AllDirectories)
            .Select(f=>Path.GetRelativePath(stage,f).Replace('\\','/')).ToHashSet(StringComparer.Ordinal);
        Check(files.SetEquals(networks.Keys),"missing or unexpected indexes: "+
            string.Join(", ",networks.Keys.Except(files).Concat(files.Except(networks.Keys))));
        List<string> lines=["path\tcount\tfree\tpaid\tunknown\tbytes"];
        long[] totals=new long[3];
        foreach (var (rel,map) in networks)
        {
            var fees=Validate(rel,stage,map);
            int count=fees.Sum();
            lines.Add($"{rel}\t{count}\t{fees[1]}\t{fees[2]}\t{fees[0]}\t{32L+12L*count}");
            for (int i=0;i<3;i++) totals[i]+=fees[i];
        }
        File.WriteAllText(output,string.Join('\n',lines)+"\n");
        Console.WriteLine($"Validated {folders.Length} maps, {networks.Count} indexes, {totals.Sum()} locations, "+
            $"{totals[1]} free, {totals[2]} paid, {totals[0]} unknown, {32L*networks.Count+12*totals.Sum()} bytes.");
    }

    public static void Run()
    {
        var tmp=Directory.CreateTempSubdirectory("parking-test-");
        try
        {
            string dir=tmp.FullName, src=Path.Combine(dir,"a.osm.pbf"), other=Path.Combine(dir,"b.osm.pbf");
            string map=Path.Combine(dir,"links/m5/map.bin"), output=Path.Combine(dir,"parking.bin");
            // Deliberately different from a scale computed from the latitude.
            var grid=new Projection(55,37,60000);
            Descriptors.Write(Path.GetDirectoryName(map),grid,"Test",[0,0,1,1]);
            var nodes=new List<OsmNode>();
            OsmPoint P(int x,int y,Tags tags=null)
            {
                var p=new OsmPoint(nodes.Count+1,grid.Lat-y/111320d,grid.Lon+x/grid.Scale);
                nodes.Add(new(p.Id,p.Lat,p.Lon,tags ?? []));
                return p;
            }
            static Tags Lot(string fee) => new() { ["amenity"]="parking",["fee"]=fee };
            static OsmPoint[] Close(params OsmPoint[] path) => [..path,path[0]];
            P(50,-1,Lot("no"));
            P(10,-1,Lot("yes"));
            P(20,-1,new(){["amenity"]="parking"});
            P(0,0,new(Lot("no")){["fee:conditional"]="yes @ (Mo-Fr)"});
            P(1,0,Lot("yes;no"));
            P(2,0,new(Lot("no")){["charge"]="5"});
            P(3,0,new(Lot("yes")){["motor_vehicle"]="no"});
            P(4,0,new(Lot("no")){["access"]="private"});
            P(5,0,new(Lot("no")){["access"]="customers"});
            P(6,0,new(Lot("no")){["access:conditional"]="private @ (Mo-Fr)"});
            P(7,0,new(Lot("no")){["disused"]="yes"});
            P(8,0,new(Lot("no")){["capacity"]="0"});
            P(900000,0,Lot("no"));
            P(11,14,new(){["amenity"]="parking_entrance"});
            P(15,15,new(){["amenity"]="parking_entrance",["parking_entrance"]="exit"});
            // The central parking entrance of the second lot lies in a hole.
            P(55,15,new(){["amenity"]="parking_entrance"});
            var a=P(40,10); var b=P(70,20);
            OsmWay[] ways=[
                new(100,Close(P(10,10),P(20,10),P(20,20),P(10,20)),Lot("no")),
                new(101,[a,P(70,10),b],[]),
                new(102,[b,P(40,20),a],[]),
                new(103,Close(P(50,12),P(60,12),P(60,18),P(50,18)),[]),
                new(104,[P(48,15),P(49,15)],new(){["highway"]="service",["access"]="private"}),
                new(105,[P(43,15),P(44,15)],new(){["highway"]="service",["service"]="parking_aisle"}),
                new(106,[P(1,30),P(5,30),P(9,30)],Lot("no")),
                new(107,Close(P(100,10),P(120,10),P(120,20),P(100,20)),new(Lot("no")){["access"]="customers"})
            ];
            TestPbf.Write(src,nodes.ToArray(),ways,[
                new(120,[new(101,'w',"outer"),new(102,'w',"outer"),new(103,'w',"inner")],
                    new(Lot("yes")){["type"]="multipolygon"})
            ]);
            // A conflicting duplicate must never surface as free.
            TestPbf.Write(other,[nodes[0] with { Tags=Lot("yes") }],[]);
            Parking.Run([map,output,src,other]);
            byte[] data=File.ReadAllBytes(output);
            (int X,int Y,int Fee)[] expected=[
                (10,-1,2),(20,-1,0),(50,-1,0),(0,0,0),(1,0,0),(2,0,0),
                (11,14,1),(44,15,2),(5,30,1)
            ];
            Check(data.Length==32+12*expected.Length && data.AsSpan().StartsWith("PRK1"u8) &&
                BitConverter.ToInt32(data,4)==expected.Length,"header, duplicate handling and filtering");
            Check(data.AsSpan(8,24).SequenceEqual(File.ReadAllBytes(map).AsSpan(8,24)),"projection");
            for (int i=0;i<expected.Length;i++)
            {
                int at=32+i*12;
                var row=(BitConverter.ToInt32(data,at),BitConverter.ToInt32(data,at+4),BitConverter.ToInt32(data,at+8));
                Check(row==expected[i],$"entry {i} is {row}, expected {expected[i]}");
            }
            var manifest=Path.Combine(dir,"manifest.tsv");
            File.WriteAllText(manifest,$"network\tfile\nm5\t{other}\nm5\t{src}\n");
            string stage=Path.Combine(dir,"stage"),index=Path.Combine(stage,"links/m5/parking.bin");
            Parking.Run(["--atlas",manifest,dir,stage]);
            Check(data.SequenceEqual(File.ReadAllBytes(index)),"shared M5 index");
            Descriptors.Write(Path.Combine(dir,"maps/view"),grid,"view",[0,0,1,1],"m5");
            Report(dir,stage,Path.Combine(dir,"summary.tsv"));
            foreach (int pos in new[] {0,4,8,40,44})
            {
                var invalid=data.ToArray();
                if (pos==44) data.AsSpan(32,12).CopyTo(invalid.AsSpan(44)); // duplicate
                else invalid[pos]^=7; // signature, count, projection or fee
                File.WriteAllBytes(index,invalid);
                bool rejected=false;
                try { Validate("links/m5/parking.bin",stage,Descriptor(Path.GetDirectoryName(map))); }
                catch (InvalidDataException) { rejected=true; }
                Check(rejected,"accepted corrupt index at byte "+pos);
            }
            try { Parking.Run([map,src,src]); throw new InvalidDataException("Overwrote source file"); }
            catch (ArgumentException) { }
            File.WriteAllText(map,"bad");
            bool failed=false;
            try { Parking.Run([map,output,src]); }
            catch (InvalidDataException) { failed=true; }
            Check(failed && data.SequenceEqual(File.ReadAllBytes(output)),"bad projection preserves old index");
        }
        finally { tmp.Delete(true); }
        Console.WriteLine("PRK1 parking tests passed.");
    }
}
