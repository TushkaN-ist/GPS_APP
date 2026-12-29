using System.IO.Compression;

namespace Maps;

internal static class TrackTests
{
    public static void Run()
    {
        var work = Directory.CreateTempSubdirectory("gps-tracks-");
        string FileIn(string name) => Path.Combine(work.FullName,name);
        static void Check(bool value)
        {
            if (!value) throw new InvalidDataException("Invalid TRK1 export");
        }
        try
        {
            var grid = new Projection(55,37);
            OsmPoint left = new(1,54.998,36.98), right = new(2,54.998,37.02), missing = new(3,0,0);
            string input = FileIn("train.osm.pbf"), path = FileIn("tiles.trk");
            TestPbf.Write(input, [new(1,left.Lat,left.Lon,new()),new(2,right.Lat,right.Lon,new())],
            [
                new(10,[left,right],new(){["railway"]="rail"}),
                new(11,[right,left],new(){["railway"]="rail"}),
                new(12,[left,right],new(){["railway"]="subway"}),
                new(13,[left,right],new(){["railway"]="tram",["highway"]="residential"}),
                new(14,[left,right],new(){["railway"]="rail",["service"]="yard"}),
                new(15,[left,right],new(){["railway"]="abandoned"})
            ]);
            RegionTiles.Build([input], [FileIn("map.geo")],FileIn("tiles.nam"),null,grid);
            Check(new FileInfo(FileIn("map.geo")).Length>0); // Keep the road under a tram track.
            byte[] generated = File.ReadAllBytes(path);
            RegionTiles.Run(["--tracks",path,"--center","55","37",input,input]);
            Check(generated.SequenceEqual(File.ReadAllBytes(path)));
            using var reader = new BinaryReader(new MemoryStream(generated));
            Check(reader.ReadBytes(4).AsSpan().SequenceEqual("TRK1"u8));
            int count=reader.ReadInt32();
            Check(count>0 && reader.ReadDouble()==grid.Lat && reader.ReadDouble()==grid.Lon && reader.ReadDouble()==grid.Scale);
            var index=Enumerable.Range(0,count+1).Select(_ => (Key:reader.ReadUInt32(), Offset:reader.ReadInt32())).ToArray();
            Check(index[0].Offset==reader.BaseStream.Position && index[^1]==(uint.MaxValue,generated.Length));
            int[] classes = new int[3];
            for (int i=0; i<count; ++i)
            {
                var (key,offset) = index[i];
                Check(index[i+1].Key>key && index[i+1].Offset>offset);
                using var source = new MemoryStream(generated,offset,index[i+1].Offset-offset);
                using var packed = new ZLibStream(source,CompressionMode.Decompress);
                using var sector = new MemoryStream();
                packed.CopyTo(sector);
                Check(sector.Length is > 0 and <= 124*1024 && sector.Length%8==0);
                sector.Position=0;
                using var data = new BinaryReader(sector);
                ulong previous=0;
                while (sector.Position<sector.Length)
                {
                    ulong record=data.ReadUInt64();
                    Check(record>previous);
                    previous=record;
                    classes[key>>24] |= 1<<(int)(record>>60);
                    Check((record&65535)<=1048 && ((record>>16)&65535)<=1048 &&
                          ((record>>32)&65535)<=1048 && ((record>>48)&4095)<=1048);
                }
            }
            Check(classes.SequenceEqual(new[]{15,14,8}));
            TestPbf.Write(input, [new(1,left.Lat,left.Lon,new()),new(2,right.Lat,right.Lon,new())],
                [new(20,[left,missing,right],new(){["railway"]="rail"}),
                 new(21,[left,right],new(){["railway"]="rail",["construction"]="yes"})]);
            RegionTiles.Build([input],[FileIn("empty.geo")],FileIn("empty.nam"),null,grid);
            Check(!File.Exists(FileIn("empty.trk")));
            bool missingData=false;
            try { RegionTiles.Run(["--tracks",path,"--center","55","37",input]); }
            catch (InvalidDataException) { missingData=true; }
            Check(missingData && generated.SequenceEqual(File.ReadAllBytes(path)));
            bool unsafePath=false;
            try { RegionTiles.Run(["--tracks",input,"--center","55","37",input]); }
            catch (ArgumentException) { unsafePath=true; }
            Check(unsafePath);
        }
        finally { work.Delete(true); }
    }
}
