using Pt = (int X, int Y);
using Tags = System.Collections.Generic.Dictionary<string,string>;

namespace Maps;

// PRK1 stores the access point of each public car park in the road grid.
// The PSP looks up rows by projected Y without loading the complete index.
internal static class Parking
{
    static bool Public(Tags t)
    {
        static bool Open(string value) => value is null or "yes" or "public" or "permissive" or "designated" or "official" or "unknown";
        static bool Active(string value) => value is not (null or "no" or "0" or "false");
        return Open(t.GetValueOrDefault("access")) && Open(t.GetValueOrDefault("vehicle")) &&
               Open(t.GetValueOrDefault("motor_vehicle")) && Open(t.GetValueOrDefault("motorcar")) &&
               Open(t.GetValueOrDefault("parking:access")) &&
               !Active(t.GetValueOrDefault("disused")) && !Active(t.GetValueOrDefault("construction")) &&
               !Active(t.GetValueOrDefault("abandoned")) && !Active(t.GetValueOrDefault("proposed")) &&
               !Active(t.GetValueOrDefault("locked")) && !Active(t.GetValueOrDefault("private")) &&
               t.GetValueOrDefault("parking") is not ("private" or "customers" or "no" or "disabled" or "residents") &&
               t.GetValueOrDefault("capacity") != "0" &&
               !t.ContainsKey("access:conditional") && !t.ContainsKey("motor_vehicle:conditional") &&
               !t.ContainsKey("motorcar:conditional") && !t.ContainsKey("vehicle:conditional");
    }

    static bool Lot(Tags t) => t.GetValueOrDefault("amenity")=="parking" && Public(t);

    internal static int Fee(Tags t)
    {
        if (t.Keys.Any(k => k.StartsWith("fee:",StringComparison.Ordinal) ||
                            k.StartsWith("charge:",StringComparison.Ordinal))) return 0;
        return t.GetValueOrDefault("fee") switch {
            "yes" or "1" or "true" => 2,
            "no" or "0" or "false" when !t.ContainsKey("charge") => 1,
            _ => 0
        };
    }

    readonly record struct Entry(Pt Point,int Priority);
    sealed class Builder(Projection grid)
    {
        readonly Dictionary<Pt,int> lots=[];
        readonly Dictionary<Pt,List<Entry>> entries=[];
        readonly List<(Pt[] Outer,Pt[][] Holes,int Fee)> polygons=[];
        readonly HashSet<long> blocked=[];

        void Add(Pt p,int fee)
        {
            if (p.X < -Graph.WideHalf || p.X >= Graph.WideHalf || p.Y < -Graph.WideHalf || p.Y >= Graph.WideHalf) return;
            if (lots.TryGetValue(p,out int old) && old!=fee) fee=0;
            lots[p]=fee;
        }

        void Entrance(Pt p,int priority)
        {
            Pt cell=(p.X>>6,p.Y>>6);
            if (!entries.TryGetValue(cell,out var list)) entries[cell]=list=[];
            list.Add(new(p,priority));
        }

        void Node(OsmNode n)
        {
            if ((n.Tags.ContainsKey("barrier") || n.Tags.ContainsKey("access")) &&
                (Profiles.NodeAccess(n.Tags)&Profiles.Car)==0) blocked.Add(n.Id);
            if (Lot(n.Tags)) Add(grid.Project(n.Lat,n.Lon),Fee(n.Tags));
            if (n.Tags.GetValueOrDefault("amenity")=="parking_entrance" && Public(n.Tags) &&
                n.Tags.GetValueOrDefault("parking_entrance")!="exit" && n.Tags.GetValueOrDefault("entrance")!="exit")
                Entrance(grid.Project(n.Lat,n.Lon),3);
        }

        void Way(OsmWay w)
        {
            if (w.Nodes.Length<2) return;
            if (Lot(w.Tags) && w.Nodes[0].Id!=w.Nodes[^1].Id && w.Nodes.All(n=>n.Valid))
            {
                var middle=w.Nodes[w.Nodes.Length/2];
                Add(grid.Project(middle.Lat,middle.Lon),Fee(w.Tags));
            }
            if (w.Tags.GetValueOrDefault("highway")!="service") return;
            var (f,b)=Profiles.Directions(w.Tags);
            if (((f|b)&Profiles.Car)==0) return;
            int priority=w.Tags.GetValueOrDefault("service")=="parking_aisle" ? 2 : 1;
            for (int i=0;i<w.Nodes.Length;i++)
            {
                var n=w.Nodes[i];
                if (!n.Valid || blocked.Contains(n.Id) ||
                    (i==0 && (b&Profiles.Car)==0) || (i==w.Nodes.Length-1 && (f&Profiles.Car)==0)) continue;
                Entrance(grid.Project(n.Lat,n.Lon),priority);
            }
        }

        void Area(OsmArea a)
        {
            foreach (var poly in a.Polygons)
                polygons.Add((Addresses.Project(poly.Outer,grid),
                    poly.Holes.Select(h=>Addresses.Project(h,grid)).ToArray(),Fee(a.Tags)));
        }

        void Place(Pt[] outer,Pt[][] holes,int fee)
        {
            var shape=new AddressBoundary([outer,..holes]);
            Pt center=((shape.MinX+shape.MaxX)/2,(shape.MinY+shape.MaxY)/2);
            Pt best=shape.Inside(center) ? center : outer[0];
            long score=long.MaxValue;
            // Reject roads inside holes and those across the street.
            if (shape.MaxX-shape.MinX>5000 || shape.MaxY-shape.MinY>5000) return;
            for (int y=shape.MinY>>6;y<=shape.MaxY>>6;y++)
            for (int x=shape.MinX>>6;x<=shape.MaxX>>6;x++)
            {
                if (!entries.TryGetValue((x,y),out var candidates)) continue;
                foreach (var e in candidates)
                {
                    var p=e.Point;
                    long dx=p.X-center.X, dy=p.Y-center.Y;
                    long rank=(3-e.Priority)*100000000L+dx*dx+dy*dy;
                    if (rank>score || (rank==score && p.CompareTo(best)>=0)) continue;
                    if (!shape.Inside(p) && !outer.Contains(p)) continue;
                    best=p;
                    score=rank;
                }
            }
            Add(best,fee);
        }

        internal void Scan(string file)
        {
            Osm.Read(file,node:Node,way:Way,area:Area,areaFilter:Lot);
            foreach (var p in polygons) Place(p.Outer,p.Holes,p.Fee);
            entries.Clear();
            polygons.Clear();
            blocked.Clear();
        }

        internal void Write(string output)
        {
            Addresses.Save(output,w=>
            {
                w.Write("PRK1"u8); w.Write(lots.Count);
                Addresses.WriteProjection(w,grid);
                foreach (var (p,fee) in lots.OrderBy(k=>k.Key.Y).ThenBy(k=>k.Key.X))
                {
                    w.Write(p.X); w.Write(p.Y); w.Write(fee);
                }
            });
            Console.WriteLine($"{output}\t{lots.Count}\t{lots.Values.Count(v=>v==1)}\t{lots.Values.Count(v=>v==2)}\t{lots.Values.Count(v=>v==0)}");
        }
    }

    internal static void Build(string[] files,Projection grid,string output)
    {
        var data=new Builder(grid);
        foreach (var file in files) data.Scan(file);
        data.Write(output);
    }

    internal static void Run(string[] args) =>
        NetworkIndex.Run(args, "parking", "output\ttotal\tfree\tpaid\tunknown", Build);
}
