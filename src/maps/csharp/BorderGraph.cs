using System.Buffers.Binary;
using System.Globalization;
using System.IO.Compression;
using System.Text;
using Pt = (int X, int Y);
using Arc = (int To, uint Weight, int Via);

namespace Maps;

// BDR1 uses byte offsets into the original MCZ2 hierarchy as vertex IDs.
// A crossing always identifies one OSM node in both local projections.
internal static partial class BorderGraph
{
    const int MaxRegions = 128, MaxPorts = 16384, MaxLocal = 384;
    const int HeaderSize = 24, RegionSize = 96, PortSize = 16;
    const int Half = Graph.WideHalf, CellBits = 11, Side = 768, Cells = Side * Side;
    const int RoadHeader = 32, SnapStart = RoadHeader + 4*(Cells + 1);
    const int PageSize = 4096, LinkSize = 12, PlaceSize = 12;
    const uint CanUse = 0x80008000;
    static readonly CultureInfo Inv = CultureInfo.InvariantCulture;

    sealed class Region(string id, string dir, Projection projection)
    {
        public readonly string Id = id, Directory = dir;
        public readonly Projection Grid = projection;
        public readonly List<Port> Candidates = [], Ports = [];
        public int RoadBytes, VertexBegin, First, Matrix, Forward, NForward, Backward, NBackward;
        public bool Winter;
        public string RoadFile;

        // Follow the same SEAS directory as the PSP. Never build an index
        // over a summer fallback if a winter override was declared.
        public void SelectProfile(int mode, bool winter)
        {
            Winter = winter;
            string file = $"roads{mode}.bin";
            RoadFile = Path.Combine(Directory,file);
            string metadata = Path.Combine(Directory,"seasons.bin");
            if (!File.Exists(metadata)) return;
            using var input = new BinaryReader(File.OpenRead(metadata));
            if (input.BaseStream.Length != 28 || !input.ReadBytes(4).AsSpan().SequenceEqual("SEAS"u8))
                throw new InvalidDataException($"Invalid seasonal directory for {Id}");
            int[] sizes = new int[6];
            for (int i=0; i<sizes.Length; i++)
            {
                sizes[i]=input.ReadInt32();
                if ((i<3 || sizes[i]!=0) && sizes[i]<RoadHeader)
                    throw new InvalidDataException($"Invalid seasonal profile size for {Id}");
            }
            int slot=mode>>1;
            if (winter && sizes[3+slot]!=0)
            {
                slot+=3;
                RoadFile=Path.Combine(Directory,"winter",file);
            }
            if (new FileInfo(RoadFile).Length!=sizes[slot])
                throw new InvalidDataException($"Wrong size for {RoadFile}");
        }
    }

    sealed class Port(Region region, Pt point)
    {
        public readonly Region Region = region;
        public readonly Pt Point = point;
        public int Node, Index, Sailing;
        public Port Peer;
    }

    sealed record Crossing(Port A, Port B, long Osm, int Class, Ferry Line=null);
    readonly record struct Place(int X, int Y, int Forward, int Backward);

    // Page logical addresses match the PSP reader. All fields are 4-byte
    // aligned, so even records straddling a page need only word reads.
    sealed class Roads : IDisposable
    {
        public int EquivalentMasks => options?.EquivalentMasks ?? 1;
        readonly FileStream file;
        readonly int bytes;
        readonly int[] offsets;
        readonly byte[][] pages;
        readonly byte[] packed = new byte[PageSize + 64];
        readonly Dictionary<(int From,int To,int Via),double> lengths = [];
        readonly Dictionary<int,Arc[]> links = [];
        readonly RoadOptions options;
        readonly int flags;
        public readonly int VertexBegin, PackedBytes;

        public Roads(string path, int mode, int flags)
        {
            file = new FileStream(path,FileMode.Open,FileAccess.Read,FileShare.Read,1,FileOptions.RandomAccess);
            try
            {
                using var input = new BinaryReader(file,Encoding.UTF8,true);
                if (!input.ReadBytes(4).AsSpan().SequenceEqual("MCZ2"u8) ||
                    input.ReadInt32() != 1 || input.ReadInt32() != mode)
                    throw new InvalidDataException($"Invalid MCZ2 road profile: {path}");
                int vertices = input.ReadInt32();
                VertexBegin = input.ReadInt32();
                bytes = input.ReadInt32();
                int original = input.ReadInt32(), shortcuts = input.ReadInt32();
                if (vertices is <= 0 or > 30000000 || original < 0 || shortcuts < 0 ||
                    VertexBegin != SnapStart + vertices*8 ||
                    bytes != VertexBegin + vertices*12L + (original + (long)shortcuts)*LinkSize ||
                    file.Length > int.MaxValue)
                    throw new InvalidDataException($"Invalid MCZ2 layout: {path}");
                PackedBytes = (int)file.Length;
                pages = new byte[(bytes-1)/PageSize+1][];
                offsets = new int[pages.Length+1];
                var table = new byte[offsets.Length*4];
                file.ReadExactly(table);
                int start = RoadHeader+table.Length;
                for (int i = 0; i < offsets.Length; i++)
                {
                    int value = BinaryPrimitives.ReadInt32LittleEndian(table.AsSpan(4*i));
                    if (value > PackedBytes || (i == 0 ? value != start :
                        value <= offsets[i-1] || value - offsets[i-1] > packed.Length))
                        throw new InvalidDataException($"Invalid MCZ2 page offsets: {path}");
                    offsets[i] = value;
                }
                if (offsets[^1] != PackedBytes || Word(RoadHeader) != SnapStart ||
                    Word(RoadHeader+Cells*4) != VertexBegin)
                    throw new InvalidDataException($"Invalid MCZ2 index: {path}");
                this.flags=flags;
                if (flags!=0)
                    options=new RoadOptions(Path.Combine(Path.GetDirectoryName(path),$"opt{mode}.bin"),
                        mode,bytes,PackedBytes,VertexBegin);
            }
            catch { file.Dispose(); throw; }
        }

        public void Dispose()
        {
            options?.Dispose();
            file.Dispose();
        }

        byte[] Inflate(int index)
        {
            file.Position = offsets[index];
            int size = offsets[index+1]-offsets[index];
            file.ReadExactly(packed.AsSpan(0,size));
            using var source = new MemoryStream(packed,0,size,false);
            using var inflater = new ZLibStream(source,CompressionMode.Decompress);
            var data = new byte[Math.Min(PageSize,bytes-index*PageSize)];
            inflater.ReadExactly(data);
            if (inflater.ReadByte() != -1) throw new InvalidDataException("Overlong MCZ2 page");
            return pages[index] = data;
        }

        int Word(int pos)
        {
            int index = pos/PageSize;
            var page = pages[index] ?? Inflate(index);
            return BinaryPrimitives.ReadInt32LittleEndian(page.AsSpan(pos & (PageSize-1)));
        }

        Place ReadPlace(int id)
        {
            if (id < VertexBegin || id > bytes-PlaceSize || (id-VertexBegin)%12 != 0)
                throw new InvalidDataException("Invalid road vertex");
            int x = Word(id), y = Word(id+4), degrees = Word(id+8);
            int f = degrees & 0xffff, b = degrees >>> 16;
            if (f+b >= 8192 || id > bytes-PlaceSize-LinkSize*(f+b) ||
                x < -Half || x >= Half || y < -Half || y >= Half)
                throw new InvalidDataException("Invalid MCZ2 vertex or degree");
            return new Place(x,y,f,b);
        }

        // Even a single goal-only copy may represent a banned turn. Reject
        // all ambiguous coordinates before checking the two access flags.
        public int Snap(Pt point)
        {
            int x = point.X+Half, y = point.Y+Half;
            if ((uint)x >= 2*Half || (uint)y >= 2*Half) return 0;
            int cell = (y >> CellBits)*Side + (x >> CellBits);
            int start = Word(RoadHeader+cell*4), end = Word(RoadHeader+cell*4+4);
            if (start < SnapStart || end < start || end > VertexBegin ||
                (start-SnapStart)%8 != 0 || (end-start)%8 != 0)
                throw new InvalidDataException("Invalid MCZ2 snap cell");
            const int mask = (1<<CellBits)-1;
            int key = (x & mask) | ((y & mask)<<16);
            int vertex = 0;
            for (int pos = start; pos < end; pos += 8)
            {
                uint xy = (uint)Word(pos);
                if ((xy & (mask | (mask<<16))) != key) continue;
                if (vertex != 0 || (xy & CanUse) != CanUse) return 0;
                vertex = Word(pos+4);
                Place v = ReadPlace(vertex);
                if ((v.X,v.Y) != point) throw new InvalidDataException("Snap/Place mismatch");
            }
            return vertex;
        }

        // Many ports visit the same hubs. Decode each direction once, using
        // exactly the MCZ2 file selected by SEAS for the accompanying OPT.
        Arc[] Links(int node,bool reverse)
        {
            int key=reverse ? ~node : node;
            if (links.TryGetValue(key,out var result)) return result;
            Place place=ReadPlace(node);
            int edge=node+PlaceSize+(reverse ? place.Forward*LinkSize : 0);
            var original=new Arc[reverse ? place.Backward : place.Forward];
            for (int i=0;i<original.Length;i++,edge+=LinkSize)
                original[i]=(Word(edge),(uint)Word(edge+4),Word(edge+8));
            result=options==null ? original : options.Edges(node,reverse,flags,original).ToArray();
            foreach (var arc in result)
                if (arc.Weight is 0 or uint.MaxValue || arc.To<VertexBegin || arc.To>bytes-PlaceSize ||
                    (arc.To-VertexBegin)%12!=0 || arc.To==node || arc.Via<0 ||
                    arc.Via!=0 && (arc.Via<VertexBegin || arc.Via>bytes-PlaceSize ||
                                   (arc.Via-VertexBegin)%12!=0 || arc.Via==node || arc.Via==arc.To))
                    throw new InvalidDataException("Invalid road arc");
            links.Add(key,result);
            return result;
        }

        // Each run includes its zero-distance seed. There is deliberately no
        // nearest-point fallback and no transition between spatial neighbours.
        public void Search(int port, int start, bool reverse, List<Label> result)
        {
            var queue = new PriorityQueue<Label,uint>();
            var known = new Dictionary<int,Label>();
            var seed = new Label(port,start,0,null,0);
            known.Add(start,seed);
            queue.Enqueue(seed,0);
            while (queue.TryDequeue(out var here,out uint distance))
            {
                if (distance != here.Cost) continue;
                result.Add(here);
                foreach (var (to,weight,via) in Links(here.Node,reverse))
                {
                    if (weight >= uint.MaxValue-distance) continue;
                    uint cost = distance+weight;
                    if (!known.TryGetValue(to,out var next))
                        known.Add(to,next = new Label(port,to,cost,here,via));
                    else
                    {
                        if (next.Cost <= cost) continue;
                        next.Cost = cost;
                        next.Parent = here;
                        next.Via = via;
                    }
                    queue.Enqueue(next,cost);
                }
            }
        }

        // Expand only chains selected for the matrix. For a shortcut a -> b
        // its middle vertex has a backward link to a and a forward link to b.
        // The middle vertex can change under OPT, so the original link
        // address cannot identify the shortcut or either of its children.
        double Length(int a, int b, int via, uint weight, int depth)
        {
            if (depth >= 128) throw new InvalidDataException("Excessive MCZ2 shortcut depth");
            if (via == 0)
            {
                Place left = ReadPlace(a), right = ReadPlace(b);
                double dx = left.X-right.X, dy = left.Y-right.Y;
                return Math.Sqrt(dx*dx+dy*dy);
            }
            var key=(a,b,via);
            if (lengths.TryGetValue(key,out double total)) return total;
            Arc first=default, second=default;
            foreach (var arc in Links(via,true))
                if (arc.To==a) { first=arc; break; }
            foreach (var arc in Links(via,false))
                if (arc.To==b) { second=arc; break; }
            if (first.To==0 || second.To==0 || (ulong)first.Weight + second.Weight != weight)
                throw new InvalidDataException("Invalid MCZ2 shortcut");
            total = Length(a,via,first.Via,first.Weight,depth+1) +
                    Length(via,b,second.Via,second.Weight,depth+1);
            lengths.Add(key,total);
            return total;
        }

        public double Metres(Label hub, bool reverse)
        {
            if (hub.Metres >= 0) return hub.Metres;
            var chain = new Stack<Label>();
            for (var label = hub; label.Metres < 0; label = label.Parent) chain.Push(label);
            while (chain.TryPop(out var label))
            {
                int a = label.Parent.Node, b = label.Node;
                if (reverse) (a,b) = (b,a);
                label.Metres = label.Parent.Metres + Length(a,b,label.Via,label.Cost-label.Parent.Cost,0);
            }
            return hub.Metres;
        }
    }

    sealed class Label(int port, int node, uint cost, Label parent, int via)
    {
        public readonly int Port = port, Node = node;
        public uint Cost = cost;
        public Label Parent = parent;
        public int Via = via;
        public double Metres = parent == null ? 0 : -1;
    }

    static Region ReadRegion(string path)
    {
        string id = Path.GetFileName(path);
        if (id.Length is 0 or > 31 || id.Any(ch => !char.IsAsciiLetterOrDigit(ch) && ch != '-' && ch != '_'))
            throw new InvalidDataException($"Invalid BDR1 region id: {id}");
        using var r = new BinaryReader(File.OpenRead(Path.Combine(path,"map.bin")));
        if (r.BaseStream.Length != 112 || !r.ReadBytes(4).AsSpan().SequenceEqual("WLD1"u8) || r.ReadInt32() != 1)
            throw new InvalidDataException($"Expected WLD1 region: {path}");
        var projection = new Projection(r.ReadDouble(),r.ReadDouble(),r.ReadDouble());
        if (!(Math.Abs(projection.Lat) <= 90 && Math.Abs(projection.Lon) <= 180 &&
              projection.Scale > 0 && projection.Scale <= 111320))
            throw new InvalidDataException($"Invalid WLD1 projection: {path}");
        return new Region(id,path,projection);
    }

    static Region[] Regions(string game)
    {
        string maps = Path.Combine(game,"maps"), m5 = Path.Combine(game,"links","m5");
        var paths = new List<string>();
        if (File.Exists(Path.Combine(m5,"map.bin"))) paths.Add(m5);
        if (Directory.Exists(maps)) paths.AddRange(Directory.EnumerateDirectories(maps,"osm-*")
            .Where(p => File.Exists(Path.Combine(p,"map.bin"))).Order(StringComparer.Ordinal));
        if (paths.Count is < 2 or > MaxRegions) throw new InvalidDataException("BDR1 requires 2 to 128 regions");
        return paths.Select(ReadRegion).ToArray();
    }

    static List<Crossing> ReadCandidates(Region[] regions, string input, int mode)
    {
        var index = regions.ToDictionary(r => r.Id,StringComparer.Ordinal);
        using var reader = new StreamReader(input,new UTF8Encoding(false,true));
        if (reader.ReadLine() != "a\tb\tosm\tlat\tlon\tclass\tmodes")
            throw new InvalidDataException("Unexpected border candidate header");
        var crossings = new List<Crossing>();
        int line = 1;
        while (reader.ReadLine() is string row)
        {
            line++;
            if (string.IsNullOrWhiteSpace(row)) continue;
            var fields = row.Split('\t');
            if (fields.Length != 7 || !index.TryGetValue(fields[0],out var a) ||
                !index.TryGetValue(fields[1],out var b) || a == b ||
                !long.TryParse(fields[2],NumberStyles.None,Inv,out long osm) || osm <= 0 ||
                !double.TryParse(fields[3],NumberStyles.Float,Inv,out double lat) || !(Math.Abs(lat) <= 90) ||
                !double.TryParse(fields[4],NumberStyles.Float,Inv,out double lon) || !(Math.Abs(lon) <= 180) ||
                !int.TryParse(fields[5],NumberStyles.None,Inv,out int kind) || kind is < 0 or > 5 ||
                !int.TryParse(fields[6],NumberStyles.None,Inv,out int modes) || modes is < 1 or > 7)
                throw new InvalidDataException($"Invalid candidate or unknown region at {input}:{line}");
            if ((mode & modes) == 0) continue;
            if (string.CompareOrdinal(a.Id,b.Id) > 0) (a,b) = (b,a);
            // Verified road ends on the date line use +180 in the western
            // Chukotka extract and -180 across the same physical seam.
            static double Local(Region region,double longitude) =>
                Math.Abs(longitude)==180 ? Math.CopySign(180,region.Grid.Lon) : longitude;
            var left = new Port(a,a.Grid.Project(lat,Local(a,lon)));
            var right = new Port(b,b.Grid.Project(lat,Local(b,lon)));
            left.Peer = right;
            right.Peer = left;
            a.Candidates.Add(left);
            b.Candidates.Add(right);
            crossings.Add(new Crossing(left,right,osm,kind));
        }
        return crossings;
    }

    static void AddFerries(Region[] regions,List<Crossing> crossings,Ferry[] ferries,int mode)
    {
        foreach(var f in ferries.Where(f=>((f.Forward|f.Reverse)&mode)!=0))
        {
            var a=Array.Find(regions,x=>x.Id==f.From);
            var b=Array.Find(regions,x=>x.Id==f.To);
            if(a==null || b==null) throw new InvalidDataException($"Missing region for {f.WayId}");
            // The currently loaded departure map must be able to project
            // the entire sailing in each supported direction.
            foreach(var r in new[]{a,b}) foreach(var p in f.Points)
            {
                var (x,y)=r.Grid.Project(p.Lat,p.Lon);
                if(x < -Half || x >= Half || y < -Half || y >= Half)
                    throw new InvalidDataException($"Ferry {f.WayId} outside {r.Id}");
            }
            var p1=f.Points[0]; var p2=f.Points[^1];
            var left=new Port(a,a.Grid.Project(p1.Lat,p1.Lon));
            var right=new Port(b,b.Grid.Project(p2.Lat,p2.Lon));
            left.Peer=right;
            right.Peer=left;
            a.Candidates.Add(left);
            b.Candidates.Add(right);
            crossings.Add(new Crossing(left,right,f.WayId,6,f));
        }
    }

    static Roads Open(Region r,int mode,int flags=0) => new(r.RoadFile,mode,flags);

    static int Match(Region[] regions,List<Crossing> crossings,int mode)
    {
        foreach (var region in regions)
        {
            using var roads = Open(region,mode);
            region.RoadBytes = roads.PackedBytes;
            region.VertexBegin = roads.VertexBegin;
            foreach (var p in region.Candidates) p.Node = roads.Snap(p.Point);
        }

        // Reserve one exact match per adjacent pair before filling remaining
        // slots with the highest road classes. Preserve geographic scan order
        // within the same class. The same local node can serve different peers.
        var pairs = crossings.GroupBy(c => (c.A.Region,c.B.Region));
        var usable = new List<(Crossing Crossing,int Rank)>();
        foreach (var pair in pairs)
        {
            var seen = new HashSet<(int,int)>();
            int rank = 0;
            foreach (var c in pair.OrderByDescending(c => c.Class))
                if (c.A.Node != 0 && c.B.Node != 0 && seen.Add((c.A.Node,c.B.Node)))
                    usable.Add((c,rank++));
            if (rank == 0)
                Console.WriteLine($"Mode {mode}: no exact crossing for {pair.Key.Item1.Id} / {pair.Key.Item2.Id} ({pair.Count()} candidates)");
        }
        int count = 0;
        foreach (var item in usable.OrderBy(x => x.Rank != 0).ThenByDescending(x => x.Crossing.Class).ThenBy(x => x.Rank))
        {
            if (count == MaxPorts) break;
            var c = item.Crossing;
            if (c.A.Region.Ports.Count == MaxLocal || c.B.Region.Ports.Count == MaxLocal ||
                c.A.Region==c.B.Region && c.A.Region.Ports.Count>MaxLocal-2) continue;
            c.A.Region.Ports.Add(c.A);
            c.B.Region.Ports.Add(c.B);
            count += 2;
        }
        int next = 0;
        foreach (var r in regions)
        {
            r.First = next;
            foreach (var p in r.Ports) p.Index = next++;
        }
        Console.WriteLine($"Mode {mode}: {crossings.Count} candidates, {usable.Count} distinct valid crossings, {count/2} selected");
        return count;
    }

    struct PathCost
    {
        public Label From, To;
        public readonly uint Cost => From == null ? uint.MaxValue : From.Cost+To.Cost;
    }

    static List<Label> Labels(Roads roads,List<Port> ports,bool reverse)
    {
        var labels = new List<Label>();
        for (int i = 0; i < ports.Count; i++) roads.Search(i,ports[i].Node,reverse,labels);
        labels.Sort((a,b) => a.Node != b.Node ? a.Node.CompareTo(b.Node) : a.Port.CompareTo(b.Port));
        return labels;
    }

    // A directed path exists only through a common upward CH hub. An absent
    // intersection is unreachable, irrespective of how close the entries lie.
    static PathCost[] Join(List<Label> forward,List<Label> backward,int count)
    {
        var matrix = new PathCost[count*count];
        int i = 0, j = 0;
        while (i < forward.Count && j < backward.Count)
        {
            int id = forward[i].Node;
            if (id < backward[j].Node) { i++; continue; }
            if (id > backward[j].Node) { j++; continue; }
            int start = j;
            while (j < backward.Count && backward[j].Node == id) j++;
            while (i < forward.Count && forward[i].Node == id)
            {
                var a = forward[i++];
                for (int k = start; k < j; k++)
                {
                    var b = backward[k];
                    ref var best = ref matrix[a.Port*count+b.Port];
                    if ((ulong)a.Cost+b.Cost >= best.Cost) continue;
                    best.From = a;
                    best.To = b;
                }
            }
        }
        return matrix;
    }

    static int Offset(BinaryWriter writer) => checked((int)writer.BaseStream.Position);

    static void WriteLabels(BinaryWriter output,List<Label> labels)
    {
        foreach (var h in labels)
        {
            output.Write(h.Node);
            output.Write(h.Port);
            output.Write(h.Cost);
        }
    }

    static int WriteRegion(BinaryWriter output,Region region,int mode,int flags)
    {
        using var roads = Open(region,mode,flags);
        if (region.RoadBytes != roads.PackedBytes || region.VertexBegin != roads.VertexBegin)
            throw new InvalidDataException($"Road file changed while building {region.Id}");
        var forward = Labels(roads,region.Ports,false);
        var backward = Labels(roads,region.Ports,true);
        int count = region.Ports.Count;
        var matrix = Join(forward,backward,count);
        region.Matrix = Offset(output);
        int reachable = 0;
        foreach (var route in matrix)
        {
            uint dm = 0;
            if (route.From != null)
            {
                // Round once over the expanded geometry. Profile penalties and
                // per-edge weight rounding must never inflate the displayed km.
                double length = roads.Metres(route.From,false) + roads.Metres(route.To,true);
                dm = checked((uint)Math.Round(length*10,MidpointRounding.AwayFromZero));
                reachable++;
            }
            output.Write(route.Cost);
            output.Write(dm);
        }
        region.Forward = Offset(output);
        region.NForward = forward.Count;
        WriteLabels(output,forward);
        region.Backward = Offset(output);
        region.NBackward = backward.Count;
        WriteLabels(output,backward);
        Console.WriteLine($"Mode {mode}: {region.Id} {count} ports, {reachable}/{matrix.Length} paths, {forward.Count}+{backward.Count} labels");
        return roads.EquivalentMasks;
    }

    static uint Crc32(byte[] data)
    {
        uint crc = uint.MaxValue;
        foreach (byte value in data)
        {
            crc ^= value;
            for (int i = 0; i < 8; i++) crc = (crc >> 1) ^ ((crc & 1) == 0 ? 0u : 0xedb88320u);
        }
        return ~crc;
    }

    static void WriteIndex(BinaryWriter output,Region[] regions,int mode,int count,int tableSize,Crossing[] water,int flags)
    {
        var tables = new byte[tableSize];
        using var index = new BinaryWriter(new MemoryStream(tables));
        foreach (var r in regions)
        {
            var id = new byte[32];
            Encoding.ASCII.GetBytes(r.Id.AsSpan(),id);
            index.Write(id);
            index.Write(r.Grid.Lat);
            index.Write(r.Grid.Lon);
            index.Write(r.Grid.Scale);
            index.Write(r.RoadBytes);
            index.Write(r.VertexBegin);
            index.Write(r.First);
            index.Write(r.Ports.Count);
            index.Write(r.Matrix);
            index.Write(r.Forward);
            index.Write(r.NForward);
            index.Write(r.Backward);
            index.Write(r.NBackward);
            index.Write((flags<<1) | (r.Winter ? 1 : 0));
        }
        foreach (var region in regions)
            foreach (var port in region.Ports)
            {
                index.Write(port.Node);
                index.Write(port.Point.X);
                index.Write(port.Point.Y);
                index.Write(port.Peer.Index | (port.Sailing<<16));
            }
        if(water.Length!=0)
        {
            index.Write(water.Length);
            long previous=output.BaseStream.Position;
            output.BaseStream.Position=HeaderSize+tableSize;
            foreach(var c in water)
            {
                var f=c.Line;
                index.Write(c.A.Index);
                index.Write(c.B.Index);
                index.Write(Offset(output));
                index.Write(f.Points.Length);
                index.Write(f.Dm);
                // Penalise boarding and slow crossings, independently of
                // the physical (great-circle polyline) length in the UI.
                uint cost=(flags&1)!=0 ? f.Dm : checked(f.Dm*(mode==Profiles.Car ? 4u : 2u)+50000u);
                index.Write((f.Forward&mode)!=0 ? cost : uint.MaxValue);
                index.Write((f.Reverse&mode)!=0 ? cost : uint.MaxValue);
                index.Write(f.Flags);
                using var buf=new MemoryStream();
                using var w=new BinaryWriter(buf);
                foreach(var p in f.Points)
                {
                    w.Write((int)Math.Round(p.Lat*1e7));
                    w.Write((int)Math.Round(p.Lon*1e7));
                }
                var coords=buf.ToArray();
                output.Write(coords);
                output.Write(Crc32(coords));
            }
            output.BaseStream.Position=previous;
        }
        if (Offset(index) != tableSize) throw new InvalidDataException("BDR1 index size mismatch");
        int length = Offset(output);
        output.BaseStream.Position = 0;
        output.Write(water.Length==0 ? "BDR1"u8 : "BDR2"u8);
        output.Write(mode);
        output.Write(regions.Length);
        output.Write(count);
        output.Write(length);
        output.Write(Crc32(tables));
        output.Write(tables);
    }

    static void Build(string game,string candidates,string directory,int mode,Ferry[] ferries,bool winter,int flags,ReuseSource reuse)
    {
        var regions = Regions(game);
        foreach (var region in regions) region.SelectProfile(mode,winter);
        var crossings = ReadCandidates(regions,candidates,mode);
        AddFerries(regions,crossings,ferries,mode);
        int count = Match(regions,crossings,mode);
        if (count == 0) throw new InvalidDataException($"No exact bidirectional border nodes for mode {mode}");
        var water=crossings.Where(c=>c.Line!=null).ToArray();
        if(water.Length>256) throw new InvalidDataException("Too many ferries");
        for(int i=0;i<water.Length;i++)
        {
            var c=water[i];
            if(!c.A.Region.Ports.Contains(c.A) || !c.B.Region.Ports.Contains(c.B))
                throw new InvalidDataException($"Cannot match ferry {c.Osm} in {c.A.Region.Id} / {c.B.Region.Id}, mode {mode} ({c.A.Node},{c.B.Node})");
            c.A.Sailing=c.B.Sailing=i+1;
        }
        WriteProfile(regions,count,water,directory,mode,winter,flags,reuse,null);
    }

    static void WriteProfile(Region[] regions,int count,Crossing[] water,string directory,int mode,bool winter,
                             int flags,ReuseSource reuse,GroupCache cache)
    {
        int tableSize = regions.Length*RegionSize+count*PortSize+(water.Length==0 ? 0 : 4+32*water.Length);
        int geometry=water.Sum(c=>c.Line.Points.Length*8+4);
        Directory.CreateDirectory(directory);
        string target = Path.Combine(directory,$"borders{mode}.bin");
        string temp = target+"."+Guid.NewGuid().ToString("N")+".tmp";
        try
        {
            using (var output = new BinaryWriter(new FileStream(temp,FileMode.CreateNew,FileAccess.Write,FileShare.None,1<<20)))
            {
                output.BaseStream.Position = HeaderSize+tableSize+geometry;
                using var prior=reuse==null ? null : new ReuseIndex(
                    Path.Combine(reuse.Links,winter?"winter":"",flags!=0?$"opt{flags}":"",$"borders{mode}.bin"),mode,winter,flags);
                int copied=0;
                foreach (var r in regions)
                {
                    if (prior!=null && prior.CopyRegion(output,r,reuse,mode,winter,flags)) copied++;
                    else if (cache!=null && cache.Copy(output,r,flags)) copied++;
                    else
                    {
                        int same=WriteRegion(output,r,mode,flags);
                        cache?.Remember(target,r,Offset(output),same);
                    }
                }
                if (prior!=null || cache!=null) Console.WriteLine($"Mode {mode}: reused {copied} of {regions.Length} local matrices");
                WriteIndex(output,regions,mode,count,tableSize,water,flags);
            }
            File.Move(temp,target,true);
            Console.WriteLine($"{target}: {regions.Length} networks, {count} ports, {new FileInfo(target).Length} bytes");
        }
        finally { File.Delete(temp); }
    }

    public static void Run(string[] args)
    {
        const string usage="Usage: border_graph GAME CANDIDATES.tsv OUTPUT_DIR [--ferries MANIFEST LINES.tsv] " +
            "[--winter] [--mode 1|2|4] [--reuse-from LINKS] [--options 1..7] or --batch JOBS All|Summer|Winter MODES OPTIONS";
        if (args.Length<3) throw new ArgumentException(usage);
        bool winter=false;
        int flags=0,mode=0;
        string manifest=null,lines=null;
        ReuseSource reuse=null;
        int jobs=0;
        string season=null;
        int[] batchModes=null,batchOptions=null;
        static int[] ListOf(string list,string allowed)
        {
            string[] values=list.Split(',');
            if (values.Any(v=>v.Length!=1 || !allowed.Contains(v[0]))) throw new ArgumentException(usage);
            return values.Select(v=>v[0]-'0').Distinct().ToArray();
        }
        for (int i=3;i<args.Length;i++)
        {
            switch (args[i])
            {
                case "--reuse-from" when reuse==null && i+1<args.Length:
                    reuse=new ReuseSource(args[++i]);
                    break;
                case "--winter" when !winter:
                    winter=true;
                    break;
                case "--mode" when mode==0 && i+1<args.Length && args[i+1] is "1" or "2" or "4":
                    mode=int.Parse(args[++i],Inv);
                    break;
                case "--options" when flags==0 && i+1<args.Length && args[i+1].Length==1 &&
                                      args[i+1][0] is >= '1' and <= '7':
                    flags=int.Parse(args[++i],Inv);
                    break;
                case "--ferries" when manifest==null && i+2<args.Length:
                    manifest=args[++i];
                    lines=args[++i];
                    break;
                case "--batch" when jobs==0 && i+4<args.Length:
                    if (!int.TryParse(args[++i],NumberStyles.None,Inv,out jobs) || jobs is <1 or >12)
                        throw new ArgumentException(usage);
                    season=args[++i].ToLowerInvariant();
                    if (season is not ("all" or "summer" or "winter")) throw new ArgumentException(usage);
                    batchModes=ListOf(args[++i],"124");
                    batchOptions=ListOf(args[++i],"01234567");
                    break;
                default: throw new ArgumentException(usage);
            }
        }
        if (jobs!=0 && (flags!=0 || mode!=0 || winter)) throw new ArgumentException(usage);
        // Checking the ferry nodes against all source PBFs dominates small
        // builds. Share the verified, immutable lines across the whole batch.
        Ferry[] ferries=manifest==null ? [] : Ferry.Read(manifest,lines);
        if (jobs!=0)
        {
            var permanent=ferries.Where(f=>f.Flags==0).ToArray();
            var queue=from mask in batchOptions
                      from profile in batchModes
                      from cold in new[]{false,true}
                      where season=="all" || cold==(season=="winter")
                      select (mask,profile,cold);
            Parallel.ForEach(queue,new ParallelOptions { MaxDegreeOfParallelism=jobs }, item=>
            {
                string path=Path.Combine(args[2],item.cold ? "winter" : "",item.mask==0 ? "" : $"opt{item.mask}");
                Build(args[0],args[1],path,item.profile,item.cold ? permanent : ferries,item.cold,item.mask,reuse);
            });
            return;
        }
        if (winter) ferries=ferries.Where(f=>f.Flags==0).ToArray();
        int[] modes=mode==0 ? [1,2,4] : [mode];
        foreach (int profile in modes) Build(args[0],args[1],args[2],profile,ferries,winter,flags,reuse);
    }
}
