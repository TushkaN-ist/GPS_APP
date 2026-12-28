namespace Maps;

internal static class BorderNodeTests
{
    private static void Check(bool success, string message)
    {
        if (!success) throw new InvalidDataException(message);
    }

    public static void Run()
    {
        var root=Directory.CreateTempSubdirectory("GPS узлы ");
        try
        {
            string FileIn(string name)=>Path.Combine(root.FullName,name);
            string a=FileIn("a.osm.pbf"), b=FileIn("b.osm.pbf");
            string manifest=FileIn("manifest.tsv"), cache=FileIn("cache");
            string binary=FileIn("pairs.bin"), result=FileIn("candidates.tsv");
            const long offset=10000000000;
            void Save(string path,bool second)
            {
                var nodes=new Dictionary<long,OsmNode>();
                var ways=new List<OsmWay>();
                OsmPoint P(int row,int x)
                {
                    long id=offset+row*100+x;
                    double lat=53.0000001+row*0.1;
                    if (row==3 && x==1 && second) lat+=0.0000001;
                    var p=new OsmPoint(id,lat,49+x*0.001);
                    var tags=new Dictionary<string,string>();
                    if (row==5 && x==1) tags["barrier"]="gate";
                    nodes[id]=new(id,p.Lat,p.Lon,tags);
                    return p;
                }
                for(int row=0;row<8;row++)
                {
                    var tags=new Dictionary<string,string> { ["highway"]="primary" };
                    if(row==1 || row==2) tags["oneway"]=row==2 && second?"-1":"yes";
                    if(row==6) tags["motor_vehicle"]="no";
                    var line=new[] {P(row,0),P(row,1),P(row,2)};
                    if(row==4) line=second?line[1..]:line[..2]; // just one common endpoint
                    ways.Add(new(row+1,line,tags));
                    if(row==7 && second) ways.Add(new(100,[P(row,1),P(row,3)],tags));
                }
                OsmRelation[] rel=second ? [new(42,[new(offset+1,'n',"via")],
                    new() { ["type"]="restriction" })] : [];
                TestPbf.Write(path,nodes.Values.ToArray(),ways.ToArray(),rel);
            }
            Save(a,false);
            Save(b,true);
            // A second snapshot from the same shared graph must not create
            // self-links or add an extra arm to a matching physical road.
            File.WriteAllLines(manifest,["network\tfile",$"m5\t{a}",$"region\t{b}",$"m5\t{a}"]);
            for(int i=0;i<3;i++) BorderNodes.Run(["scan",manifest,cache,i.ToString()]);
            BorderNodes.Run(["join",manifest,cache,binary]);
            BorderNodes.Run(["pick",manifest,binary,result]);
            var lines=File.ReadAllLines(result);
            Check(lines[0]=="a\tb\tosm\tlat\tlon\tclass\tmodes","Border header");
            var found=new Dictionary<long,int>();
            foreach(var line in lines.Skip(1))
            {
                var fields=line.Split('\t');
                Check(fields.Length==7 && fields[0]=="m5" && fields[1]=="region","Wrong network IDs");
                Check(fields[3].EndsWith("000001") && fields[4]=="49.0010000" && fields[5]=="5",
                    "Coordinate precision or road class");
                found.Add(long.Parse(fields[2])-offset,int.Parse(fields[6]));
            }
            Check(found.Count==4 && found[101]==7 && found[201]==2 && found[401]==7 && found[601]==6,
                "Direction, restricted turn, barrier, crossing, coordinate mismatch or shared endpoint");
            File.SetLastWriteTimeUtc(b,File.GetLastWriteTimeUtc(b).AddMinutes(-5));
            try
            {
                BorderNodes.Run(["join",manifest,cache,binary]);
                throw new Exception("Stale border cache accepted");
            }
            catch(InvalidDataException) { }
        }
        finally { root.Delete(true); }
    }
}
