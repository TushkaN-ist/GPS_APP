using System.IO.Compression;
using Pt = (int X, int Y);

namespace Maps;

internal static class BorderGraphTests
{
    static readonly Projection Grid = new(55,40);
    static readonly Pt[] Points = [(0,0),(3,4),(6,0),(7,0),(8,0),(8,0),(9,0),(10,0)];

    static void Check(bool ok,string detail)
    {
        if (!ok) throw new InvalidDataException($"Border graph test failed: {detail}");
    }

    // A -> B -> C is a shortcut. C -> A costs less and is a single
    // segment. Another vertex only reaches C, and a nearby island has no
    // connection to any other point. Both copies at x=8 must be rejected.
    static void WriteProfile(string dir,int mode,bool inaccessible=false)
    {
        using var raw = new MemoryStream();
        using var writer = new BinaryWriter(raw);
        const int cells = 768*768, snaps = 32+(cells+1)*4;
        int vertex = snaps+Points.Length*8;
        int[] forward = [1,1,0,0,0,0,0,1], backward = [1,1,0,0,0,0,0,0];
        int[] positions = new int[Points.Length];
        int size = vertex;
        for (int i = 0; i < Points.Length; i++)
        {
            positions[i] = size;
            size += 12*(1+forward[i]+backward[i]);
        }

        void Header(BinaryWriter target,bool disk)
        {
            target.Write(disk ? "MCZ2"u8 : "MCH2"u8);
            target.Write(1); target.Write(mode); target.Write(Points.Length);
            target.Write(vertex); target.Write(size);
            target.Write(4); target.Write(1);
        }

        void Edge(int to,int cost,int via = -1)
        {
            writer.Write(positions[to]);
            writer.Write(cost);
            writer.Write(via == -1 ? 0 : positions[via]);
        }

        Header(writer,false);
        for (int i = 0; i <= cells; i++) writer.Write(i <= 384*768+384 ? snaps : vertex);
        for (int i = 0; i < Points.Length; i++)
        {
            writer.Write((ushort)(Points[i].X|0x8000));
            writer.Write((ushort)(Points[i].Y|(i == 6 || inaccessible ? 0 : 0x8000)));
            writer.Write(positions[i]);
        }
        for (int i = 0; i < Points.Length; i++)
        {
            writer.Write(Points[i].X); writer.Write(Points[i].Y);
            writer.Write((ushort)forward[i]); writer.Write((ushort)backward[i]);
            if (i == 0) { Edge(2,140,1); Edge(2,90); }
            if (i == 1) { Edge(2,70); Edge(0,70); }
            if (i == 7) Edge(2,60);
        }
        Check(raw.Length == size,"synthetic profile size");

        using var output = new BinaryWriter(File.Create(Path.Combine(dir,$"roads{mode}.bin")));
        Header(output,true);
        int pages = (size+4095)/4096;
        int[] offsets = new int[pages+1];
        output.BaseStream.Position = 32+offsets.Length*4;
        for (int i = 0; i < pages; i++)
        {
            offsets[i] = (int)output.BaseStream.Position;
            using var z = new ZLibStream(output.BaseStream,CompressionLevel.Fastest,true);
            z.Write(raw.GetBuffer(),i*4096,Math.Min(4096,size-i*4096));
        }
        offsets[pages] = (int)output.BaseStream.Position;
        output.BaseStream.Position = 32;
        foreach (int offset in offsets) output.Write(offset);
    }

    // No restricted roads in this fixture: empty OPT pages inherit all
    // MCZ2 links. Even this case needs the matching per-season descriptor.
    static void WriteOptions(string dir,int mode)
    {
        using var baseRoad=new BinaryReader(File.OpenRead(Path.Combine(dir,$"roads{mode}.bin")));
        baseRoad.BaseStream.Position=16;
        int begin=baseRoad.ReadInt32(), raw=baseRoad.ReadInt32();
        int pages=(raw-begin+4095)/4096;
        int size=32+4*(pages+1);
        using var w=new BinaryWriter(File.Create(Path.Combine(dir,$"opt{mode}.bin")));
        w.Write("OPT1"u8);
        w.Write(1); w.Write(mode); w.Write(raw); w.Write((int)baseRoad.BaseStream.Length);
        w.Write(begin); w.Write(size); w.Write(pages);
        for (int i=0;i<=pages;i++) w.Write(size);
    }

    // The tiny profile occupies one options page. In the shortest variant
    // the two legs of the shortcut both cost 50. Excluding tolls replaces
    // the shortcut by a direct segment and removes the last one-way arm.
    static void PatchOptions(string dir,int mode)
    {
        using var file=File.Open(Path.Combine(dir,$"opt{mode}.bin"),FileMode.Open,FileAccess.ReadWrite);
        using var r=new BinaryReader(file);
        using var w=new BinaryWriter(file);
        file.Position=20;
        int begin=r.ReadInt32();
        Check(file.Length==40,"expected one empty options page");
        file.Position=40;
        using (var z=new ZLibStream(file,CompressionLevel.Fastest,true))
        using (var page=new BinaryWriter(z))
        {
            void Edit(int offset,bool reverse,Action<BinaryWriter> payload)
            {
                using var buffer=new MemoryStream();
                using var edit=new BinaryWriter(buffer);
                payload(edit);
                page.Write((ushort)(offset/2+(reverse ? 1 : 0)));
                page.Write((ushort)buffer.Length);
                page.Write(buffer.ToArray());
            }
            const byte noToll=1<<2, other=255-noToll;
            Edit(0,false,edit=>{
                edit.Write(new byte[]{7,other,100,1,noToll});
                edit.Write7BitEncodedInt(begin+72);
                edit.Write(new byte[]{60,0});
            });
            Edit(0,true,edit=>edit.Write(new byte[]{6,60}));
            Edit(36,false,edit=>edit.Write(new byte[]{6,50}));
            Edit(36,true,edit=>edit.Write(new byte[]{6,50}));
            Edit(132,false,edit=>edit.Write(new byte[]{7,other,40}));
        }
        int size=(int)file.Position;
        file.Position=24; w.Write(size);
        file.Position=36; w.Write(size);
    }

    static void CheckProfile(string file,int mode,bool winter=false,int options=0)
    {
        byte[] raw = File.ReadAllBytes(file);
        uint U(int pos) => BitConverter.ToUInt32(raw,pos);
        int I(int pos) => BitConverter.ToInt32(raw,pos);
        Check(raw.AsSpan(0,4).SequenceEqual("BDR1"u8) && I(4) == mode && I(8) == 2 &&
            I(12) == 8 && I(16) == raw.Length,"header, duplicate and inaccessible snaps");
        const int begin = 24+96*2, end = begin+16*8;
        uint crc = uint.MaxValue;
        for (int p = 24; p < end; p++)
        {
            uint v = crc^raw[p];
            for (int i = 0; i < 8; i++) v = (v&1) == 1 ? 0xedb88320^(v>>1) : v>>1;
            crc = v;
        }
        Check(~crc == U(20),"table CRC");
        for (int i = 0; i < 8; i++)
        {
            int p = begin+16*i, j = I(p+12);
            Check(I(begin+16*j+12) == i && j/4 != i/4 && I(begin+16*j+4) == I(p+4),"peer");
        }
        for (int k = 0; k < 2; k++)
        {
            int reg = 24+k*96;
            Check(I(reg+64) == 4*k && I(reg+68) == 4,"region");
            Check(I(reg+92)==((options<<1)|(winter ? 1 : 0)),"season and options covered by CRC");
            int nodeBegin = begin+16*4*k;
            int[] x = Enumerable.Range(0,4).Select(i => I(nodeBegin+16*i+4)).ToArray();
            Check(x.Order().SequenceEqual(new[] { 0,6,7,10 }),"exact usable nodes only");
            int matrix = I(reg+72);
            for (int i = 0; i < 4; i++)
                for (int j = 0; j < 4; j++)
                {
                    int p = matrix+8*(i*4+j);
                    (uint Cost,uint Dm) expected = (x[i],x[j]) switch
                    {
                        (0,6) when options==2 => (60,60),
                        (10,6) or (10,0) when options==2 => (uint.MaxValue,0),
                        (0,6) => (140,100), (6,0) => (90,60),
                        (10,6) => (60,40), (10,0) => (150,100),
                        _ when i == j => (0,0),
                        _ => (uint.MaxValue,0)
                    };
                    if ((options&1)!=0 && expected.Cost!=uint.MaxValue) expected.Cost=expected.Dm;
                    Check(U(p) == expected.Cost && U(p+4) == expected.Dm,$"matrix {x[i]} to {x[j]}");
                }

            for (int h = 0; h < 2; h++)
            {
                int p = I(reg+76+8*h), count = I(reg+80+8*h), last = 0;
                var seeds = new HashSet<int>();
                for (int i = 0; i < count; i++, p += 12)
                {
                    Check(I(p) >= last,"label order");
                    last = I(p);
                    if (U(p+8) != 0) continue;
                    int ix = I(p+4);
                    Check(I(nodeBegin+16*ix) == last,"seed");
                    seeds.Add(ix);
                }
                Check(seeds.Count == 4,"all seeds");
            }
        }
    }

    static void CheckFerryAccess()
    {
        Dictionary<string,string> tags=new(){["route"]="ferry",["motor_vehicle"]="yes",["foot"]="yes"};
        Check(Ferry.Directions(tags)==(3,3),"do not infer bicycle from passenger access");
        tags["oneway"]="-1";
        Check(Ferry.Directions(tags)==(0,3),"reverse ferry");
        tags["oneway:foot"]="no";
        Check(Ferry.Directions(tags)==(2,3),"foot override");
        tags["access"]="no";
        Check(Ferry.Directions(tags)==(0,0),"closed ferry");
        tags.Remove("access");
        tags["surface"]="ice";
        Check(Ferry.Directions(tags)==(0,0),"ice road is not a ferry");
        tags.Remove("surface");
        tags.Remove("oneway");
        var a=new OsmPoint(1,62,130);
        var b=new OsmPoint(2,62,130.01);
        var c=new OsmPoint(3,62,130.02);
        Dictionary<long,OsmWay> lines=new() {
            [10]=new(10,[a,b],tags),[11]=new(11,[c,b],tags) };
        Ferry trip=Ferry.Join("a","b",7,1,[10,-11],lines);
        Check(trip.Points.SequenceEqual(new[]{a,b,c}) && trip.Forward==3 && trip.Reverse==3 &&
              trip.Dm is >10400 and <10500,"joined ferry geometry and distance");
        void Reject(long[] ids)
        {
            try { Ferry.Join("a","b",7,1,ids,lines); }
            catch (InvalidDataException) { return; }
            throw new InvalidDataException("Invalid ferry accepted");
        }
        Reject([10,11]);
        Reject([10,99]);
        lines[11]=new(11,[b with{Id=77},c],tags);
        Reject([10,11]); // Same coordinates alone cannot establish continuity.
        lines[11]=new(11,[b,c],new(){["highway"]="service",["access"]="private"});
        Reject([10,11]);
    }

    // Two overlapping parts share a primary road and a cycle-accessible
    // side road. Compare the cached export to the independent CLI profiles.
    static void CheckAutomaticGroup(string root)
    {
        var parts = new[] { (Id:"osm-west", Pbf:Path.Combine(root,"left.pbf")),
                            (Id:"osm-east", Pbf:Path.Combine(root,"right.pbf")) };
        void WritePart(string path,long offset)
        {
            OsmWay Road(int x,string kind,string bike)
            {
                var points=Enumerable.Range(-1,3).Select(i=>new OsmPoint(offset+x+i+10,
                    Grid.Lat+i*.001,Grid.Lon+x/Grid.Scale)).ToArray();
                return new(offset+x+100,points,new() { ["highway"]=kind,["bicycle"]=bike });
            }
            OsmWay[] ways=[Road(0,"primary","no"),Road(6,"residential","yes")];
            var nodes=ways.SelectMany(w=>w.Nodes).Select(n=>new OsmNode(n.Id,n.Lat,n.Lon,new())).ToArray();
            TestPbf.Write(path,nodes,ways);
        }
        foreach (var (id,pbf) in parts)
        {
            string dir=Path.Combine(root,"maps",id);
            Descriptors.Write(dir,Grid,id,new int[4]);
            WritePart(pbf,0);
            foreach (int mode in new[]{1,2,4})
            {
                WriteProfile(dir,mode);
                WriteOptions(dir,mode);
                PatchOptions(dir,mode);
            }
        }
        // Identical road bytes but a different, empty set of winter edits.
        string west=Path.Combine(root,"maps",parts[0].Id);
        string winter=Directory.CreateDirectory(Path.Combine(west,"winter")).FullName;
        WriteProfile(winter,1);
        WriteOptions(winter,1);
        using (var meta=new BinaryWriter(File.Create(Path.Combine(west,"seasons.bin"))))
        {
            meta.Write("SEAS"u8);
            foreach (int mode in new[]{1,2,4,1})
                meta.Write((int)new FileInfo(Path.Combine(west,$"roads{mode}.bin")).Length);
            meta.Write(0); meta.Write(0);
        }
        int last=0;
        int modes=ExportBorders.Build(root,parts,(n,_)=>{ Check(n>=last && n<=100,"group progress"); last=n; });
        Check(last==100 && modes==Profiles.All,"automatic modes");
        string links=Path.Combine(root,"links"),cold=Path.Combine(root,"cold");
        string[] files=Directory.GetFiles(links,"borders?.bin",SearchOption.AllDirectories);
        Check(files.Length==48 && BitConverter.ToInt32(File.ReadAllBytes(Path.Combine(links,"borders1.bin")),12)==4,
            "two exact crossings in 48 profiles");
        string input=BorderNodes.Collect(parts,Directory.CreateDirectory(Path.Combine(root,"work")).FullName,(_,_)=>{});
        BorderGraph.Run([root,input,cold,"--batch","2","All","1,2,4","0,1,2,3,4,5,6,7"]);
        foreach(string file in files)
        {
            string relative=Path.GetRelativePath(links,file);
            Check(File.ReadAllBytes(file).SequenceEqual(File.ReadAllBytes(Path.Combine(cold,relative))),
                "reused matrix differs for "+relative);
        }
        Directory.Move(links,Path.Combine(root,"prior"));
        WriteProfile(winter,1,true);
        using (var meta=new BinaryWriter(File.OpenWrite(Path.Combine(west,"seasons.bin"))))
        {
            meta.BaseStream.Position=16;
            meta.Write((int)new FileInfo(Path.Combine(winter,"roads1.bin")).Length);
        }
        Check(ExportBorders.Build(root,parts,(_,_)=>{})==(Profiles.All|8) &&
            !File.Exists(Path.Combine(links,"winter","borders1.bin")),"no phantom winter crossing");
        Directory.Move(links,Path.Combine(root,"seasonal"));
        string island=Path.Combine(root,"maps","osm-island");
        Descriptors.Write(island,Grid,"island",new int[4]);
        foreach (int mode in new[]{1,2,4})
        {
            WriteProfile(island,mode);
            WriteOptions(island,mode);
        }
        string third=Path.Combine(root,"island.pbf");
        WritePart(third,2000);
        bool warning=false;
        modes=ExportBorders.Build(root,[..parts,("osm-island",third)],
            (_,msg)=>warning|=msg.StartsWith("Не все части связаны"));
        Check(modes==0 && warning && File.Exists(Path.Combine(links,"borders1.bin")),
            "partial coverage must be reported and usable crossings retained");
        Directory.Move(links,Path.Combine(root,"partial"));
        WritePart(parts[1].Pbf,1000);
        Check(ExportBorders.Build(root,parts,(_,_)=>{})==0 && !Directory.Exists(links),
            "same coordinates without shared node IDs must not create links");
    }

    public static void Run()
    {
        CheckFerryAccess();
        var temp = Directory.CreateTempSubdirectory("border-graph-");
        try
        {
            CheckAutomaticGroup(Path.Combine(temp.FullName,"split"));
            foreach (string dir in new[] { Path.Combine(temp.FullName,"links","m5"),
                                         Path.Combine(temp.FullName,"maps","osm-trial") })
            {
                Descriptors.Write(dir,Grid,"Trial",new int[4]);
                foreach (int mode in new[] { 1,2,4 }) WriteProfile(dir,mode);
            }
            string input = Path.Combine(temp.FullName,"candidates.tsv");
            string output = Path.Combine(temp.FullName,"out");
            using (var t = new StreamWriter(input))
            {
                t.WriteLine("a\tb\tosm\tlat\tlon\tclass\tmodes");
                int osm = 1;
                foreach (int x in new[] { 0,6,7,8,9,10,11 })
                    t.WriteLine(FormattableString.Invariant($"m5\tosm-trial\t{osm++}\t{Grid.Lat:R}\t{Grid.Lon+x/Grid.Scale:R}\t5\t7"));
            }
            BorderGraph.Run([temp.FullName,input,output]);
            foreach (int mode in new[] { 1,2,4 })
                CheckProfile(Path.Combine(output,$"borders{mode}.bin"),mode);

            // Insert a third network before osm-trial. Its peer and global
            // port numbers move, while osm-trial retains all local rows.
            string reference=Path.Combine(temp.FullName,"links");
            File.Copy(Path.Combine(output,"borders1.bin"),Path.Combine(reference,"borders1.bin"));
            string larger=Path.Combine(temp.FullName,"expanded");
            foreach(string item in new[]{"links/m5","maps/osm-a","maps/osm-trial"})
            {
                string dir=Path.Combine(larger,item);
                Descriptors.Write(dir,Grid,"Trial",new int[4]);
                WriteProfile(dir,1);
            }
            string longer=Path.Combine(larger,"more.tsv");
            File.WriteAllText(longer,File.ReadAllText(input)+
                FormattableString.Invariant($"m5\tosm-a\t100\t{Grid.Lat:R}\t{Grid.Lon:R}\t5\t7\n"));
            string cold=Path.Combine(larger,"full"),warm=Path.Combine(larger,"cached");
            BorderGraph.Run([larger,longer,cold,"--mode","1"]);
            BorderGraph.Run([larger,longer,warm,"--reuse-from",reference,"--batch","2","Summer","1","0"]);
            Check(File.ReadAllBytes(Path.Combine(cold,"borders1.bin")).SequenceEqual(
                File.ReadAllBytes(Path.Combine(warm,"borders1.bin"))),"unchanged sections after adding a network");
            // A damaged reference directory must never replace a good build.
            byte[] corrupt=File.ReadAllBytes(Path.Combine(reference,"borders1.bin"));
            corrupt[24]^=1;
            File.WriteAllBytes(Path.Combine(reference,"borders1.bin"),corrupt);
            bool rejected=false;
            try { BorderGraph.Run([larger,longer,warm,"--reuse-from",reference,"--mode","1"]); }
            catch(InvalidDataException) { rejected=true; }
            Check(rejected && File.ReadAllBytes(Path.Combine(cold,"borders1.bin")).SequenceEqual(
                File.ReadAllBytes(Path.Combine(warm,"borders1.bin"))),"reject corrupt cache and preserve output");

            string root=Path.Combine(temp.FullName,"links","m5");
            string winterDir=Path.Combine(root,"winter");
            Directory.CreateDirectory(winterDir);
            string car=Path.Combine(root,"roads1.bin");
            string overrideFile=Path.Combine(winterDir,"roads1.bin");
            using (var meta=new BinaryWriter(File.Create(Path.Combine(root,"seasons.bin"))))
            {
                meta.Write("SEAS"u8);
                foreach(int mode in new[]{1,2,4,1})
                    meta.Write((int)new FileInfo(Path.Combine(root,$"roads{mode}.bin")).Length);
                meta.Write(0); meta.Write(0);
            }
            string[] winterArgs=[temp.FullName,input,Path.Combine(output,"winter"),"--winter"];
            bool failed=false;
            try { BorderGraph.Run(winterArgs); }
            catch(FileNotFoundException) { failed=true; }
            Check(failed,"never substitute summer for a missing override");
            File.Move(car,overrideFile);
            BorderGraph.Run(winterArgs);
            foreach (int mode in new[] {1,2,4})
                CheckProfile(Path.Combine(winterArgs[2],$"borders{mode}.bin"),mode,true);

            string[] custom=[temp.FullName,input,Path.Combine(output,"winter","opt6"),
                             "--options","6","--mode","1","--winter"];
            WriteOptions(Path.Combine(temp.FullName,"maps","osm-trial"),1);
            failed=false;
            try { BorderGraph.Run(custom); }
            catch(FileNotFoundException) { failed=true; }
            Check(failed,"never use unmodified roads when the option file is missing");
            WriteOptions(winterDir,1);
            BorderGraph.Run(custom);
            CheckProfile(Path.Combine(custom[2],"borders1.bin"),1,true,6);
            PatchOptions(winterDir,1);
            PatchOptions(Path.Combine(temp.FullName,"maps","osm-trial"),1);
            BorderGraph.Run([temp.FullName,input,output,"--batch","2","Winter","1","1,2,6"]);
            foreach (int mask in new[] {1,2,6})
                CheckProfile(Path.Combine(output,"winter",$"opt{mask}","borders1.bin"),1,true,mask);
            // Shift the first vertex without changing the page count, mode,
            // raw size or packed size. A mismatched index must be rejected.
            using (var stream=File.Open(Path.Combine(winterDir,"opt1.bin"),FileMode.Open,FileAccess.ReadWrite))
            using (var reader=new BinaryReader(stream))
            using (var writer=new BinaryWriter(stream))
            {
                stream.Position=20;
                int begin=reader.ReadInt32();
                stream.Position=20;
                writer.Write(begin+12);
            }
            failed=false;
            try { BorderGraph.Run(custom); }
            catch(InvalidDataException) { failed=true; }
            Check(failed,"reject mismatched OPT1 vertex origin");
            CheckProfile(Path.Combine(custom[2],"borders1.bin"),1,true,6);
            foreach (string invalid in new[] { "0", "8", "-1", "1.5" })
            {
                failed=false;
                try { BorderGraph.Run([..custom[..4],invalid,..custom[5..]]); }
                catch(ArgumentException) { failed=true; }
                Check(failed,"invalid option mask");
            }
        }
        finally { temp.Delete(true); }
    }
}
