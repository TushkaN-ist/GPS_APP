namespace Maps;

// Match the metre projection and long-edge subdivision of Graph.CreateArcs.
// The routing profiles share this scan, including their winter overrides.
// Records only restrict existing arcs, never add connections at crossings.
internal static class RoadTags
{
    internal static bool Dirt(Dictionary<string,string> tags)
    {
        if (tags.TryGetValue("surface",out string surface) && surface is not ("" or "unknown"))
            return surface is "dirt" or "ground" or "earth" or "unpaved" or "gravel" or "fine_gravel"
                or "compacted" or "sand" or "mud" or "grass" or "grass_paver" or "clay" or "pebblestone"
                or "rock" or "stone" or "woodchips" or "soil" or "loose_gravel" or "crushed_stone";
        return tags.GetValueOrDefault("tracktype") is "grade2" or "grade3" or "grade4" or "grade5" ||
               tags.GetValueOrDefault("highway")=="track" && tags.GetValueOrDefault("tracktype")!="grade1";
    }

    internal static int Toll(Dictionary<string,string> tags, string direction)
    {
        int mask=0;
        bool booth=tags.GetValueOrDefault("barrier")=="toll_booth" || tags.GetValueOrDefault("highway")=="toll_gantry";
        if (!booth && !tags.Keys.Any(k=>k=="toll" || k.StartsWith("toll:",StringComparison.Ordinal))) return 0;
        string Read(string key) => tags.GetValueOrDefault(key+direction) ?? tags.GetValueOrDefault(key);
        string general=Read("toll");
        string vehicle=Read("toll:vehicle") ?? general;
        static bool Paid(string value,bool fallback) => value==null ? fallback : value is "yes" or "true" or "1" or "all";
        if (Paid(Read("toll:motorcar") ?? Read("toll:motor_vehicle") ?? vehicle,booth)) mask|=Profiles.Car;
        if (Paid(Read("toll:foot") ?? general,false)) mask|=Profiles.Foot;
        if (Paid(Read("toll:bicycle") ?? vehicle,false)) mask|=Profiles.Bike;
        return mask;
    }

    public static void Build(string[] files, Projection grid, string output)
    {
        using var w=new BinaryWriter(new FileStream(output,FileMode.Create,FileAccess.Write,FileShare.None,1<<20));
        int tagged=0, toll=0;
        void Record(int x,int y,int u,int v,int flags)
        {
            w.Write(x); w.Write(y); w.Write(u); w.Write(v); w.Write(flags);
        }
        foreach(var file in files)
        {
            Osm.Read(file,node:n=>{
                if (!n.Tags.ContainsKey("toll") && n.Tags.GetValueOrDefault("barrier")!="toll_booth"
                    && n.Tags.GetValueOrDefault("highway")!="toll_gantry") return;
                int flags=Toll(n.Tags,"");
                if(flags==0) return;
                var (x,y)=grid.Project(n.Lat,n.Lon);
                Record(x,y,x,y,flags|256);
            },way:way=>{
                if(!way.Tags.ContainsKey("highway") && !way.Tags.ContainsKey("ice_road")) return;
                int forward=Toll(way.Tags,":forward"), backward=Toll(way.Tags,":backward");
                int flags=forward | (backward<<3) | (Dirt(way.Tags)?64:0);
                if (flags==0) return;
                if((flags&63)!=0) toll++;
                tagged++;
                for(int i=1;i<way.Nodes.Length;++i)
                {
                    var a=way.Nodes[i-1]; var b=way.Nodes[i];
                    if(!a.Valid || !b.Valid) continue;
                    var (x,y)=grid.Project(a.Lat,a.Lon);
                    var (u,v)=grid.Project(b.Lat,b.Lon);
                    int length=Graph.Distance(u-x,v-y);
                    int count=length<=3000 ? 1 : (length+2979)/2980;
                    int px=x, py=y;
                    for(int j=1;j<=count;j++)
                    {
                        int nx=x+(int)Math.Round((double)j*(u-x)/count);
                        int ny=y+(int)Math.Round((double)j*(v-y)/count);
                        Record(px,py,nx,ny,flags);
                        px=nx; py=ny;
                    }
                }
            });
        }
        Console.WriteLine($"{tagged} marked ways, including {toll} toll ways, {w.BaseStream.Position/20} records");
    }

    public static void Run(string[] args)
    {
        if(args.Length<3) throw new ArgumentException("road_tags MAP.bin OUTPUT.raw PBF...");
        using var r=new BinaryReader(File.OpenRead(args[0]));
        if(!r.ReadBytes(4).AsSpan().SequenceEqual("WLD1"u8) || r.ReadUInt32()!=1)
            throw new InvalidDataException("Expected WLD1 projection");
        Build(args[2..],new Projection(r.ReadDouble(),r.ReadDouble(),r.ReadDouble()),args[1]);
    }
}
