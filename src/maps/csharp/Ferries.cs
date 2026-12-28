using System.Globalization;

namespace Maps;

// A reviewed line is an ordered list of directed OSM ways. A positive ID
// follows OSM node order. Both terminals must be actual road nodes, not just
// the closest road to a pier. Access tags can only narrow the reviewed modes.
internal sealed record Ferry(string From, string To, long WayId, int Forward, int Reverse,
                             int Flags, OsmPoint[] Points, uint Dm)
{
    internal static (int Forward,int Reverse) Directions(Dictionary<string,string> tags)
    {
        if (tags.GetValueOrDefault("route")!="ferry" ||
            SeasonRoads.WinterOnly(tags) ||
            tags.GetValueOrDefault("access") is "no" or "private" ||
            tags.Any(t=>t.Key.EndsWith(":conditional",StringComparison.Ordinal))) return (0,0);
        // No implicit vehicle or passenger access on a line marked only route=ferry.
        static bool Yes(string v) => v is "yes" or "designated" or "permissive" or "1" or "true";
        int f=0,r=0;
        foreach (var (mode,keys) in new (int,string[])[]{
            (1,["motorcar","motor_vehicle","vehicle"]),(2,["foot"]),(4,["bicycle","vehicle"])})
        {
            string First(string prefix,string suffix)
            {
                foreach(var k in keys)
                    if(tags.TryGetValue(prefix+k+suffix,out string s)) return s;
                return null;
            }
            string one=First("oneway:","") ?? tags.GetValueOrDefault("oneway","no");
            if (one is not ("yes" or "true" or "1" or "-1" or "reverse" or "no" or "false" or "0")) continue;
            bool Allowed(string direction)
            {
                if (tags.TryGetValue("access:"+direction,out var access) && !Yes(access)) return false;
                foreach(var k in keys)
                {
                    if(tags.TryGetValue(k+":"+direction,out string d)) return Yes(d);
                    if(tags.TryGetValue(k,out string a)) return Yes(a);
                }
                return false;
            }
            if (one is not ("-1" or "reverse") && Allowed("forward")) f|=mode;
            if (!Yes(one) && Allowed("backward")) r|=mode;
        }
        return (f,r);
    }

    internal static uint Distance(OsmPoint[] p)
    {
        double metres=0;
        const double rad=Math.PI/180;
        for(int i=1;i<p.Length;i++)
        {
            var a=p[i-1]; var b=p[i];
            double y=Math.Sin((b.Lat-a.Lat)*rad/2),x=Math.Sin((b.Lon-a.Lon)*rad/2);
            double h=y*y+Math.Cos(a.Lat*rad)*Math.Cos(b.Lat*rad)*x*x;
            metres+=12742000*Math.Asin(Math.Sqrt(Math.Clamp(h,0,1)));
        }
        if(!(metres>=10 && metres<=1500000)) throw new InvalidDataException("Invalid ferry length");
        return (uint)Math.Round(metres*10);
    }

    internal static Ferry Join(string from,string to,int modes,int flags,long[] path,
                                Dictionary<long,OsmWay> lines)
    {
        if(modes is <1 or >7 || flags is <0 or >1 || path.Length==0)
            throw new InvalidDataException("Invalid ferry profile");
        List<OsmPoint> points=[];
        int f=modes,r=modes,land=0;
        foreach(long id in path)
        {
            if(!lines.TryGetValue(Math.Abs(id),out var w) || w.Nodes.Length<2 || w.Nodes.Any(p=>!p.Valid))
                throw new InvalidDataException($"Missing or incomplete ferry way {id}");
            bool terminal=w.Tags.ContainsKey("highway") && w.Tags.GetValueOrDefault("route")!="ferry";
            // Some vehicle berths are behind a check-in gate. Permit only
            // reviewed terminal approaches at the END of the ferry shape.
            // These edges never enter the public road network.
            if(terminal && (points.Count==0 || w.Tags.GetValueOrDefault("highway") is not ("primary" or "secondary" or "service") || Profiles.WinterOnly(w.Tags) ||
                w.Tags.GetValueOrDefault("access") is "private" or "no" || (land+=checked((int)Distance(w.Nodes)))>20000)
                || !terminal && land>0)
                throw new InvalidDataException($"Invalid terminal approach {id}");
            var (along,back)=terminal ? Profiles.Directions(w.Tags) : Directions(w.Tags);
            f &= id>0 ? along : back;
            r &= id>0 ? back : along;
            if(w.Tags.TryGetValue("seasonal",out string s) && s!="no") flags|=1;
            var ns=id>0 ? w.Nodes : w.Nodes.Reverse().ToArray();
            if(points.Count>0 && points[^1]!=ns[0]) throw new InvalidDataException($"Discontinuous ferry at {id}");
            points.AddRange(ns.Skip(points.Count==0 ? 0 : 1));
        }
        if(points.Count>4096 || points[0].Id==points[^1].Id || (f|r)==0)
            throw new InvalidDataException($"Inaccessible or invalid ferry {path[0]}");
        var geometry=points.ToArray();
        return new(from,to,path[0],f,r,flags,geometry,Distance(geometry));
    }

    internal static Ferry[] Read(string manifest,string file)
    {
        var sources=File.ReadAllLines(manifest).Skip(1).Select(s=>s.Split('\t')).ToLookup(a=>a[0],a=>a[1]);
        var rows=File.ReadAllLines(file);
        if(rows.Length<2 || rows[0]!="from\tto\tways\tmodes\tseasonal\tname")
            throw new InvalidDataException("Invalid ferry catalog");
        var plans=rows.Skip(1).Where(s=>!string.IsNullOrWhiteSpace(s)).Select(s=>{
            var a=s.Split('\t');
            if(a.Length!=6 || !sources.Contains(a[0]) || !sources.Contains(a[1]))
                throw new InvalidDataException("Unknown ferry network: "+s);
            var masks=a[3].Split('/').Select(int.Parse).ToArray();
            if(masks.Length is <1 or >2 || masks.Any(v=>v is <0 or >7))
                throw new InvalidDataException("Invalid directional ferry profile");
            return (From:a[0],To:a[1],Ways:a[2].Split(',').Select(s=>long.Parse(s.Split('@')[0])).ToArray(),
                    End:a[2].Contains('@') ? long.Parse(a[2].Split('@')[1]) : 0,
                    F:masks[0],R:masks[^1],Flags:int.Parse(a[4],CultureInfo.InvariantCulture));
        }).ToArray();
        var ids=plans.SelectMany(p=>p.Ways).Select(Math.Abs).ToHashSet();
        var networks=plans.SelectMany(p=>new[]{p.From,p.To}).Distinct().ToArray();
        var lines=new Dictionary<long,OsmWay>();
        foreach(string area in networks)
        foreach(string path in sources[area])
        {
            Osm.Read(path,wayIds:ids,way:w=>{
                if(w.Nodes.Any(p=>!p.Valid)) return;
                if(lines.TryGetValue(w.Id,out var prior) &&
                    (!prior.Nodes.SequenceEqual(w.Nodes) || Directions(prior.Tags)!=Directions(w.Tags)))
                    throw new InvalidDataException($"Conflicting ferry way {w.Id}");
                lines[w.Id]=w;
            });
        }
        var result=plans.Select(p=>{
            var parts=new Dictionary<long,OsmWay>(lines);
            if(p.End!=0)
            {
                long last=p.Ways[^1];
                var w=lines[Math.Abs(last)];
                int i=Array.FindIndex(w.Nodes,n=>n.Id==p.End);
                if(i<0 || !w.Tags.ContainsKey("highway")) throw new InvalidDataException("Invalid gate approach");
                parts[w.Id]=w with{Nodes=last>0 ? w.Nodes[..(i+1)] : w.Nodes[i..]};
            }
            var f=Join(p.From,p.To,p.F|p.R,p.Flags,p.Ways,parts);
            if(((f.Forward&p.F)|(f.Reverse&p.R))==0) throw new InvalidDataException("Closed ferry direction");
            return f with {Forward=f.Forward&p.F,Reverse=f.Reverse&p.R};
        }).ToArray();
        var checkedIds=result.SelectMany(p=>p.Points).Select(n=>n.Id).ToHashSet();
        foreach(string area in networks)
        {
            var ports=result.Where(p=>p.From==area).Select(p=>p.Points[0])
                .Concat(result.Where(p=>p.To==area).Select(p=>p.Points[^1])).Distinct().ToHashSet();
            var roads=new HashSet<OsmPoint>();
            foreach(string path in sources[area])
                Osm.Read(path,nodeIds:checkedIds,node:n=>{
                    if(Profiles.NodeAccess(n.Tags)==0 || n.Tags.GetValueOrDefault("access") is "private" or "no")
                        throw new InvalidDataException($"Closed ferry terminal {n.Id}");
                },way:w=>{
                    if(!w.Tags.ContainsKey("highway")) return;
                    foreach(var p in w.Nodes) if(ports.Contains(p)) roads.Add(p);
                });
            foreach(var p in ports)
                if(!roads.Contains(p)) throw new InvalidDataException($"No road at ferry node {p.Id} in {area}");
        }
        foreach(var f in result) Console.WriteLine($"Ferry {f.WayId}: {f.From} -> {f.To}, {f.Forward}/{f.Reverse}, {f.Dm} dm");
        return result;
    }
}
