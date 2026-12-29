using System.Numerics;
using System.Runtime.InteropServices;

namespace Maps;

// Match only physical OSM nodes on roads from distinct network folders.
// The three stages use scratch files so neither all roads nor all region
// extracts have to stay resident. The final graph still verifies snapping
// and reachability against the compressed files installed on the PSP.
internal static class BorderNodes
{
    const int Buckets = 64;
    private sealed record Source(int Number, string Network, string Path);
    [StructLayout(LayoutKind.Sequential, Pack = 1)]
    private readonly record struct Mark(long Id, long Way, long Left, long Right, int Lat, int Lon,
        byte Class, byte LeftModes, byte RightModes, byte NodeFlags);

    private static Source[] Manifest(string path)
    {
        string[] lines=File.ReadAllLines(path);
        if (lines.Length<3 || lines[0]!="network\tfile")
            throw new InvalidDataException("Expected a network/file TSV with at least two inputs.");
        return lines.Skip(1).Select((s,i) =>
        {
            var parts = s.Split('\t');
            if (parts.Length != 2 || parts[0].Length == 0 ||
                parts[0].Any(c=>!char.IsAsciiLetterOrDigit(c) && c is not '-' and not '_') ||
                !File.Exists(parts[1]))
                throw new InvalidDataException($"Invalid border source on line {i+2}");
            return new Source(i,parts[0],parts[1]);
        }).ToArray();
    }

    private static string Cache(string root, Source s) => Path.Combine(root,$"{s.Number:D3}-{s.Network}");
    private static string Bucket(string folder, int i) => Path.Combine(folder,$"{i:D2}.bin");
    private static void Scan(Source source, string root)
    {
        using var snapshot=File.Open(source.Path,FileMode.Open,FileAccess.Read,FileShare.Read);
        string folder = Cache(root,source);
        Directory.CreateDirectory(folder);
        string stamp = Path.Combine(folder,"done");
        if (File.Exists(stamp)) File.Delete(stamp);
        var files = new FileStream[Buckets];
        var flags = new Dictionary<long,byte>();
        var banned = new HashSet<long>();
        long count=0;
        try
        {
            for(int i=0;i<files.Length;i++)
                files[i] = new FileStream(Bucket(folder,i),FileMode.Create,FileAccess.Write,FileShare.None,128<<10);
            Osm.Read(source.Path,node:n=>
            {
                int modes = Profiles.NodeAccess(n.Tags);
                if (n.Tags.ContainsKey("barrier")) modes |= 8;
                if (modes != Profiles.All) flags.Add(n.Id,(byte)modes);
            }, way:w=>
            {
                if (!w.Tags.TryGetValue("highway",out var road)) return;
                var (f,b) = Profiles.Directions(w.Tags);
                if ((f|b)==0) return;
                byte kind = (byte)Profiles.RoadClass(road);
                var nodes = w.Nodes;
                for(int i=0;i<nodes.Length;i++)
                {
                    var p = nodes[i];
                    if(!p.Valid) continue;
                    byte access = flags.GetValueOrDefault(p.Id,(byte)Profiles.All);
                    if ((access & (f|b))==0) continue;
                    byte Side(int j, int inbound, int outbound, out long other)
                    {
                        other=0;
                        if ((uint)j >= nodes.Length) return 0;
                        var q = nodes[j];
                        if (!q.Valid || q.Id==p.Id || (q.Lat==p.Lat && q.Lon==p.Lon)) return 0;
                        int allowed = access & flags.GetValueOrDefault(q.Id,(byte)Profiles.All);
                        other=q.Id;
                        return (byte)((allowed & inbound)|((allowed & outbound)<<3));
                    }
                    byte lm = Side(i-1,f,b,out long left), rm = Side(i+1,b,f,out long right);
                    if ((lm|rm)==0) continue;
                    var mark = new Mark(p.Id,w.Id,left,right,(int)Math.Round(p.Lat*1e7),
                        (int)Math.Round(p.Lon*1e7),kind,lm,rm,(byte)(access>>3));
                    files[(int)(p.Id & (Buckets-1))].Write(MemoryMarshal.AsBytes(new ReadOnlySpan<Mark>(in mark)));
                    count++;
                }
            }, relation:r=>
            {
                if(r.Tags.GetValueOrDefault("type")!="restriction") return;
                foreach(var m in r.Members)
                    if (m.Role=="via" && m.Type is 'n' or 'w') banned.Add(m.Type=='n'? m.Id : -m.Id);
            });
        }
        finally { foreach(var f in files) f?.Dispose(); }
        using(var file = File.Create(Path.Combine(folder,"banned.bin")))
            file.Write(MemoryMarshal.AsBytes(banned.ToArray().AsSpan()));
        var info = new FileInfo(source.Path);
        File.WriteAllText(stamp,$"{source.Path}\t{info.Length}\t{info.LastWriteTimeUtc.Ticks}");
        Console.WriteLine($"{source.Number} {source.Network} {count} points, {banned.Count} restrictions");
    }

    [StructLayout(LayoutKind.Sequential, Pack = 1)]
    private readonly record struct Candidate(long Id, long Way, long Left, long Right, int Lat, int Lon,
        byte A, byte B, byte Class, byte Forward, byte Reverse, byte Quality)
    {
        public int Modes => Forward | Reverse;
    }

    // At most two distinct arms can participate in an unambiguous through
    // movement. Duplicate ways in overlapping extracts do not add a new arm.
    private struct Junction
    {
        public long Left, Right, Way;
        public int L, R;
        public byte Class;
        public bool Crossing, Middle;
        private void Arm(long id, int modes)
        {
            if (modes==0) return;
            if (Left==0 || Left==id) { Left=id; L|=modes; }
            else if (Right==0 || Right==id) { Right=id; R|=modes; }
            else Crossing=true;
        }
        public void Add(in Mark x,HashSet<long> banned)
        {
            if (x.NodeFlags!=0 || banned.Contains(-x.Way)) Crossing=true;
            Arm(x.Left,x.LeftModes);
            Arm(x.Right,x.RightModes);
            Middle |= x.LeftModes!=0 && x.RightModes!=0;
            if (Way==0 || x.Class>Class) { Class=x.Class; Way=x.Way; }
        }
        public readonly int Mask(long id) => id==Left ? L : id==Right ? R : 0;
    }

    private static Candidate? Match(in Mark m,byte a,byte b,Junction x,Junction y)
    {
        if (x.Crossing || y.Crossing) return null;
        long left=x.Left, right=x.Right;
        if (right==0) right=y.Left==left ? y.Right : y.Left;
        if (right==0 || (y.Left!=left && y.Left!=right) ||
            (y.Right!=0 && y.Right!=left && y.Right!=right)) return null;
        int xl=x.Mask(left), xr=x.Mask(right), yl=y.Mask(left), yr=y.Mask(right);
        // For each physical arm the allowed direction must agree on every
        // extract that contains the arm. An endpoint may supply only one arm.
        int Agree(int p,int q) => p==0 ? q : q==0 ? p : p&q;
        int l=Agree(xl,yl), r=Agree(xr,yr);
        int forward=(l & (r>>3))&7, reverse=(r & (l>>3))&7;
        if ((forward|reverse)==0) return null;
        int quality = x.Middle && y.Middle ? 3 : x.Right!=0 && y.Right!=0 ? 2 : 1;
        return new(m.Id,x.Way,left,right,m.Lat,m.Lon,a,b,Math.Min(x.Class,y.Class),
            (byte)forward,(byte)reverse,(byte)quality);
    }

    private static List<Candidate> Intersect((string Folder,byte Net)[] inputs, HashSet<long> banned, int bucket)
    {
        int size = Marshal.SizeOf<Mark>();
        int[] counts = inputs.Select(row =>
        {
            long n = new FileInfo(Bucket(row.Folder,bucket)).Length;
            if (n%size != 0) throw new InvalidDataException("Incomplete border records");
            return checked((int)(n/size));
        }).ToArray();
        int total = counts.Sum(), offset = 0;
        var records = new Mark[total];
        var net = new byte[total];
        var previous = new int[total];
        var last = new Dictionary<long,int>(total);
        var shared = new HashSet<long>();
        foreach (var (index,row) in inputs.Index())
        {
            using var stream=File.OpenRead(Bucket(row.Folder,bucket));
            int n=counts[index];
            stream.ReadExactly(MemoryMarshal.AsBytes(records.AsSpan(offset,n)));
            int end=offset+n;
            for (;offset<end;offset++)
            {
                net[offset]=row.Net;
                long id=records[offset].Id;
                ref int head=ref CollectionsMarshal.GetValueRefOrAddDefault(last,id,out bool found);
                previous[offset]=found?head:-1;
                if (found && net[head]!=row.Net) shared.Add(id);
                head=offset;
            }
        }
        var result=new List<Candidate>();
        var nodes=new List<(byte Net,Junction Site)>();
        foreach (long id in shared)
        {
            if (banned.Contains(id)) continue;
            int j=last[id];
            ref readonly var first=ref records[j];
            nodes.Clear();
            bool same=true;
            do
            {
                byte owner=net[j];
                var site=new Junction();
                do
                {
                    ref readonly var m=ref records[j];
                    if (m.Lat!=first.Lat || m.Lon!=first.Lon) same=false;
                    site.Add(m,banned);
                    j=previous[j];
                } while (j!=-1 && net[j]==owner);
                nodes.Add((owner,site));
            } while (j!=-1);
            if (!same) continue;
            for(int a=nodes.Count-1;a>0;a--)
                for(int b=a-1;b>=0;b--)
                    if (Match(first,nodes[a].Net,nodes[b].Net,nodes[a].Site,nodes[b].Site) is Candidate c)
                        result.Add(c);
        }
        return result;
    }

    private static void Join(Source[] sources,string root,string file,int workers)
    {
        var ids=sources.Select(s=>s.Network).Distinct().Order(StringComparer.Ordinal).ToList();
        if (ids.Count>256) throw new ArgumentException("At most 256 road networks");
        var inputs=sources.Select(s=>(Folder:Cache(root,s), Net:(byte)ids.IndexOf(s.Network))).OrderBy(x=>x.Net).ToArray();
        var banned=new HashSet<long>();
        foreach(var s in sources)
        {
            var info=new FileInfo(s.Path);
            var folder=Cache(root,s);
            if (File.ReadAllText(Path.Combine(folder,"done"))!=$"{s.Path}\t{info.Length}\t{info.LastWriteTimeUtc.Ticks}")
                throw new InvalidDataException($"Stale border cache for {s.Path}");
            foreach(long id in MemoryMarshal.Cast<byte,long>(File.ReadAllBytes(Path.Combine(folder,"banned.bin")))) banned.Add(id);
        }
        var batches=new List<Candidate>[Buckets];
        Parallel.For(0,Buckets,new ParallelOptions { MaxDegreeOfParallelism=workers },b=>
            batches[b]=Intersect(inputs,banned,b));
        using var output=File.Create(file);
        foreach(var rows in batches)
            output.Write(MemoryMarshal.AsBytes(CollectionsMarshal.AsSpan(rows)));
        Console.WriteLine($"{batches.Sum(b=>b.Count)} shared nodes, {batches.SelectMany(b=>b).Select(c=>(c.A,c.B)).Distinct().Count()} pairs");
    }

    private readonly record struct Choice(Candidate Record, double X, double Y, double Heading, double Rank)
    {
        public readonly double Distance2(Choice p) => (X-p.X)*(X-p.X)+(Y-p.Y)*(Y-p.Y);
        public readonly bool OneWay => ((Record.Forward^Record.Reverse)&Profiles.Car)!=0;
    }

    private static List<Candidate> Select(List<Candidate> rows)
    {
        var index = new Dictionary<long,int>(rows.Count);
        for(int i=0;i<rows.Count;i++) index.Add(rows[i].Id,i);
        double north=111320d/1e7;
        double east=north*Math.Cos(rows.Average(c=>c.Lat)*Math.PI/180e7);
        (int X,int Y) Cell(Candidate c,int width) =>
            ((int)Math.Floor(c.Lon*east/width),(int)Math.Floor(c.Lat*north/width));
        var neighbourhood=rows.Select(c=>Cell(c,3000)).ToHashSet();
        var cells=new Dictionary<(int X,int Y,int Modes,int Direction),Choice>();
        foreach(var c in rows)
        {
            double heading=double.NaN;
            int direction=0;
            if (((c.Forward^c.Reverse)&Profiles.Car)!=0)
            {
                var prev=index.TryGetValue(c.Left,out int i)?rows[i]:c;
                var next=index.TryGetValue(c.Right,out int j)?rows[j]:c;
                if (prev.Id!=next.Id)
                {
                    int sign=(c.Forward&Profiles.Car)!=0?1:-1;
                    heading=Math.Atan2((next.Lat-prev.Lat)*sign*north,((double)next.Lon-prev.Lon)*sign*east);
                    direction=1+(((int)Math.Round(heading*4/Math.PI)+8)%8);
                }
                else direction=9;
            }
            // Discourage dense inner-city overlap. Prefer sparse shared corridors
            // and continuous, unambiguous through roads to isolated endpoints.
            var (gx,gy)=Cell(c,3000);
            int density=0;
            for(int x=gx-1;x<=gx+1;x++)
                for(int y=gy-1;y<=gy+1;y++)
                    if(neighbourhood.Contains((x,y))) density++;
            double rank=5+c.Class*3+c.Quality+BitOperations.PopCount((uint)c.Modes)-0.6*density;
            if ((c.Modes&Profiles.Car)!=0) rank+=3;
            if (index.ContainsKey(c.Left) && index.ContainsKey(c.Right)) rank+=1;
            var (cx,cy)=Cell(c,1000);
            var key=(cx,cy,c.Modes,direction);
            if (!cells.TryGetValue(key,out var existing) || rank>existing.Rank ||
                rank==existing.Rank && c.Id<existing.Record.Id)
                cells[key]=new(c,c.Lon*east,c.Lat*north,heading,rank);
        }
        var choices=cells.Values.ToArray();
        var nearest=Enumerable.Repeat(double.PositiveInfinity,choices.Length).ToArray();
        var chosen=new List<Candidate>();
        int covered=0;
        void Take(Choice next)
        {
            chosen.Add(next.Record);
            covered|=next.Record.Modes;
            for(int i=0;i<choices.Length;i++)
            {
                double d=next.Distance2(choices[i]);
                nearest[i]=Math.Min(nearest[i],d);
            }
        }
        while(chosen.Count<40)
        {
            double best=0;
            int slot=-1;
            for(int i=0;i<choices.Length;i++)
            {
                var t=choices[i];
                int missing=t.Record.Modes&~covered;
                if (nearest[i]==0 || missing==0 && nearest[i] < (t.Record.Class>=4? 2500000:9000000)) continue;
                double score=t.Rank*(1-0.8*90000000/(nearest[i]+90000000))+(missing==0?0:30);
                if (score>best) { best=score; slot=i; }
            }
            if (slot<0) break;
            var current=choices[slot];
            Take(current);
            if (!current.OneWay) continue;
            // Keep the opposite carriageway even though ordinary candidates
            // within a couple of kilometres of this transfer are suppressed.
            int opposite=-1;
            double distance=450*450;
            for(int j=0;j<choices.Length;j++)
            {
                var t=choices[j];
                if (!t.OneWay || nearest[j]==0 || t.Record.Class!=current.Record.Class ||
                    t.Record.Way==current.Record.Way || !(Math.Cos(t.Heading-current.Heading)<-0.5)) continue;
                double d=current.Distance2(t);
                if (d<distance) { opposite=j; distance=d; }
            }
            if (opposite>=0) Take(choices[opposite]);
        }
        return chosen;
    }

    private static void Pick(Source[] sources,string binary,string target)
    {
        var ids=sources.Select(s=>s.Network).Distinct().Order(StringComparer.Ordinal).ToList();
        var groups=new Dictionary<(byte A,byte B),List<Candidate>>();
        using(var input=File.OpenRead(binary))
        {
            var buffer=new Candidate[32768];
            int size=Marshal.SizeOf<Candidate>();
            if (input.Length%size!=0) throw new InvalidDataException("Incomplete border candidates");
            while(input.Position<input.Length)
            {
                int n=(int)Math.Min(buffer.Length,(input.Length-input.Position)/size);
                input.ReadExactly(MemoryMarshal.AsBytes(buffer.AsSpan(0,n)));
                for(int i=0;i<n;i++)
                {
                    var c=buffer[i];
                    if (!groups.TryGetValue((c.A,c.B),out var list)) groups[(c.A,c.B)]=list=new();
                    list.Add(c);
                }
            }
        }
        using var output=new StreamWriter(target);
        output.WriteLine("a\tb\tosm\tlat\tlon\tclass\tmodes");
        int count=0;
        foreach(var (key,rows) in groups.OrderBy(p=>p.Key))
        {
            var selected=Select(rows);
            Console.WriteLine($"{ids[key.A]}\t{ids[key.B]}\t{rows.Count}\t{selected.Count}\t{selected.Count(c=>c.Class>=4)}\t{selected.Count(c=>c.Quality==1)}");
            foreach(var c in selected)
                output.WriteLine(FormattableString.Invariant($"{ids[c.A]}\t{ids[c.B]}\t{c.Id}\t{c.Lat/1e7:F7}\t{c.Lon/1e7:F7}\t{c.Class}\t{c.Modes}"));
            count+=selected.Count;
        }
        Console.WriteLine($"{count} candidates in {groups.Count} pairs");
    }

    internal static string Collect(IReadOnlyList<(string Id, string Pbf)> parts,string work,Action<int,string> progress)
    {
        var sources=parts.Select((p,i)=>new Source(i,p.Id,p.Pbf)).ToArray();
        foreach (var s in sources)
        {
            progress(30*s.Number/sources.Length,$"Поиск общих узлов · {s.Number+1}/{sources.Length}");
            Scan(s,work);
        }
        progress(30,"Сопоставление дорог на границах");
        var pairs=Path.Combine(work,"pairs.bin");
        var result=Path.Combine(work,"candidates.tsv");
        Join(sources,work,pairs,Math.Min(4,Environment.ProcessorCount));
        Pick(sources,pairs,result);
        var bounds=parts.Select(p=>(p.Id,p.Pbf,Box:Osm.Header(p.Pbf))).Where(p=>p.Box.HasBounds).ToArray();
        foreach (var west in bounds.Where(p=>p.Box.East==180))
        foreach (var east in bounds.Where(p=>p.Box.West==-180 && p.Id!=west.Id &&
            p.Box.South<=west.Box.North && p.Box.North>=west.Box.South))
            DateLine.Append(west.Id,west.Pbf,east.Id,east.Pbf,result);
        return result;
    }

    public static void Run(string[] args)
    {
        const string usage="border_nodes scan MANIFEST CACHE INDEX | join MANIFEST CACHE PAIRS | pick MANIFEST PAIRS OUTPUT";
        if (args.Length!=4) throw new ArgumentException(usage);
        var sources=Manifest(args[1]);
        switch(args[0])
        {
            case "scan" when int.TryParse(args[3],out int i) && (uint)i<sources.Length:
                Scan(sources[i],args[2]);
                break;
            case "join": Join(sources,args[2],args[3],6); break;
            case "pick": Pick(sources,args[2],args[3]); DateLine.Append(args[1],args[3]); break;
            default: throw new ArgumentException(usage);
        }
    }
}
