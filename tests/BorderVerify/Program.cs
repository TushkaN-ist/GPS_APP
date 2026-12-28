using System.Buffers.Binary;
using System.Globalization;
using System.Text;

CultureInfo.CurrentCulture = CultureInfo.InvariantCulture;
bool winter = false;
int flags = 0, selected = 0;
bool valid = args.Length >= 3;
for (int i = 3; valid && i < args.Length; i++)
{
    if (args[i] == "--winter" && !winter) winter = true;
    else if (args[i] == "--options" && flags == 0 && i + 1 < args.Length &&
        args[i + 1].Length == 1 && args[i + 1][0] is >= '1' and <= '7')
        flags = int.Parse(args[++i], CultureInfo.InvariantCulture);
    else if (selected == 0 && args[i] is "1" or "2" or "4")
        selected = int.Parse(args[i], CultureInfo.InvariantCulture);
    else valid = false;
}
if (!valid)
{
    Console.Error.WriteLine("BorderVerify GAME BORDER_DIR REPORTS [1|2|4] [--winter] [--options 1..7]");
    return 2;
}

int[] profiles = selected == 0 ? [1, 2, 4] : [selected];
try
{
    Directory.CreateDirectory(args[2]);
    foreach (int mode in profiles)
    {
        string path = Path.Combine(args[1], $"borders{mode}.bin");
        var audit = new Audit(File.ReadAllBytes(path), mode, winter, flags);
        audit.Verify(args[0]);
        audit.Report(args[2]);
    }
    return 0;
}
catch (Exception error) when (error is IOException or InvalidDataException or UnauthorizedAccessException
    or OverflowException or ArgumentException)
{
    Console.Error.WriteLine(error.Message);
    return 1;
}

// Independent decoder: neither the packer nor its CH implementation is linked.
sealed class Audit(byte[] bytes, int mode, bool winter, int options)
{
    const int HeaderSize = 24, NetworkSize = 96, PortSize = 16, FerrySize = 32;
    const uint Missing = uint.MaxValue;
    record Network(string Id, double Lat, double Lon, double Scale, int First, int Count, int Matrix)
    {
        public int Reachable, Forward, Backward;
        public IEnumerable<int> Ports => Enumerable.Range(First, Count);
    }

    record Port(int Vertex, int X, int Y, int Peer, int Ferry)
    {
        public int Region;
        public bool Outbound = true;
        public double Lat, Lon;
    }

    record Ferry(int A, int B, uint Dm, uint Forward, uint Reverse, uint Flags, int Points);
    Network[] networks;
    Port[] ports;
    Ferry[] ferries;
    int cursor, winterRoads;
    bool version2;
    readonly List<string> seam = [];

    int Int(int p) => BinaryPrimitives.ReadInt32LittleEndian(bytes.AsSpan(p, 4));
    uint UInt(int p) => BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(p, 4));
    double Double(int p) => BinaryPrimitives.ReadDoubleLittleEndian(bytes.AsSpan(p, 8));

    void Require(bool ok, string detail)
    {
        if (!ok) throw new InvalidDataException($"borders{mode}.bin: {detail}");
    }

    uint Crc(int pos, int length)
    {
        uint crc = uint.MaxValue;
        foreach (byte value in bytes.AsSpan(pos, length))
        {
            crc ^= value;
            for (int i = 0; i < 8; i++)
                crc = (crc & 1) != 0 ? 0xedb88320u ^ (crc >> 1) : crc >> 1;
        }
        return ~crc;
    }

    public void Verify(string game)
    {
        version2 = bytes.AsSpan(0, 4).SequenceEqual("BDR2"u8);
        Require((version2 || bytes.AsSpan(0, 4).SequenceEqual("BDR1"u8)) &&
            Int(4) == mode && Int(8) is > 0 and <= 128 && Int(12) is > 0 and <= 16384 &&
            Int(16) == bytes.Length, "invalid header");

        networks = new Network[Int(8)];
        ports = new Port[Int(12)];
        int first = HeaderSize + networks.Length * NetworkSize;
        cursor = first + ports.Length * PortSize;
        int count = version2 ? Int(cursor) : 0;
        Require(count >= (version2 ? 1 : 0) && count <= Math.Min(256, ports.Length / 2), "ferry count");
        int water = cursor + 4;
        if (version2) cursor = water + count * FerrySize;
        Require(Crc(HeaderSize, cursor - HeaderSize) == UInt(20), "index CRC");
        for (int i = 0; i < networks.Length; i++)
            Require(Int(HeaderSize + i * NetworkSize + 92) == ((options << 1) | (winter ? 1 : 0)),
                $"network {i} season or options mismatch");

        for (int i = 0; i < ports.Length; i++)
        {
            int p = first + i * PortSize;
            int peer = Int(p + 12) & 65535, ferry = Int(p + 12) >>> 16;
            Require(peer < ports.Length && peer != i && ferry <= count, $"invalid peer at port {i}");
            ports[i] = new(Int(p), Int(p + 4), Int(p + 8), peer, ferry);
        }
        ferries = new Ferry[count];
        for (int i = 0; i < count; i++) ferries[i] = ReadFerry(water + i * FerrySize, i + 1);
        Require(ports.Count(p => p.Ferry != 0) == 2 * count, "unpaired ferry ends");

        int next = 0;
        for (int i = 0; i < networks.Length; i++)
        {
            var n = ReadNetwork(game, i, next);
            networks[i] = n;
            next += n.Count;
        }
        Require(cursor == bytes.Length && next == ports.Length, "trailing data or port count");
        Require(networks.Select(n => n.Id).Distinct().Count() == networks.Length, "duplicate network");
        for (int i = 0; i < ports.Length; i++) CheckPeer(i);
    }

    Ferry ReadFerry(int p, int id)
    {
        int a = Int(p), b = Int(p + 4), points = Int(p + 12);
        uint dm = UInt(p + 16), ab = UInt(p + 20), ba = UInt(p + 24), flags = UInt(p + 28);
        Require(a >= 0 && a < ports.Length && b >= 0 && b < ports.Length && ports[a].Peer == b &&
            ports[b].Peer == a && ports[a].Ferry == id && ports[b].Ferry == id, $"ferry {id} endpoints");
        Require(Int(p + 8) == cursor && points is >= 2 and <= 4096 && cursor + 8L * points + 4 <= bytes.Length,
            $"ferry {id} geometry range");
        Require(Crc(cursor, 8 * points) == UInt(cursor + 8 * points), $"ferry {id} geometry CRC");
        Require(dm is > 0 and <= 15000000 && ab > 0 && ba > 0 && (ab != Missing || ba != Missing) && flags <= 1,
            $"ferry {id} metadata");
        Require(!winter || flags == 0, $"seasonal ferry {id} in winter graph");
        if ((options & 1) != 0)
            Require((ab == Missing || ab == dm) && (ba == Missing || ba == dm), $"ferry {id} shortest cost");
        ports[a].Outbound = ab != Missing;
        ports[b].Outbound = ba != Missing;

        double length = 0, prevLat = 0, prevLon = 0;
        for (int j = 0; j < points; j++, cursor += 8)
        {
            double lat = Int(cursor) / 1e7, lon = Int(cursor + 4) / 1e7;
            Require(Math.Abs(lat) <= 90 && Math.Abs(lon) <= 180, "ferry coordinates");
            if (j == 0) (ports[a].Lat, ports[a].Lon) = (lat, lon);
            if (j == points - 1) (ports[b].Lat, ports[b].Lon) = (lat, lon);
            lat *= Math.PI / 180;
            lon *= Math.PI / 180;
            if (j != 0)
            {
                double x = Math.Sin((lat - prevLat) / 2), y = Math.Sin((lon - prevLon) / 2);
                double h = x * x + Math.Cos(lat) * Math.Cos(prevLat) * y * y;
                length += 2 * 6371000 * Math.Asin(Math.Sqrt(Math.Clamp(h, 0, 1)));
            }
            prevLat = lat;
            prevLon = lon;
        }
        cursor += 4;
        Require(Math.Abs(length * 10 - dm) <= 1.00001, $"ferry {id} length");
        return new(a, b, dm, ab, ba, flags, points);
    }

    void CheckOptions(string path, int begin, int rawBytes, int packedBytes)
    {
        using var r = new BinaryReader(File.OpenRead(path));
        Require(r.ReadBytes(4).AsSpan().SequenceEqual("OPT1"u8) && r.ReadInt32() == 1 &&
            r.ReadInt32() == mode && r.ReadInt32() == rawBytes && r.ReadInt32() == packedBytes &&
            r.ReadInt32() == begin, $"mismatched road options {path}");
        int size = r.ReadInt32(), pages = r.ReadInt32();
        Require(size == r.BaseStream.Length && pages > 0 && pages == (rawBytes - begin + 4095L) / 4096,
            $"invalid options size {path}");
        int previous = 32 + 4 * (pages + 1);
        for (int i = 0; i <= pages; i++)
        {
            int offset = r.ReadInt32();
            Require(offset >= previous && offset <= size && offset - previous <= 32832 &&
                (i != 0 || offset == previous),
                $"invalid options offset {i} in {path}");
            previous = offset;
        }
        Require(previous == size, $"wrong end offset {path}");
    }

    Network ReadNetwork(string game, int group, int next)
    {
        int p = HeaderSize + NetworkSize * group;
        string id = Encoding.ASCII.GetString(bytes, p, 32).TrimEnd('\0');
        Require(id.Length is > 0 and < 32 && id.All(c => char.IsAsciiLetterOrDigit(c) || c is '-' or '_'),
            $"invalid network name {group}");
        var n = new Network(id, Double(p + 32), Double(p + 40), Double(p + 48),
            Int(p + 64), Int(p + 68), Int(p + 72));
        Require(n.First == next && n.Count is >= 0 and <= 384 && next + n.Count <= ports.Length &&
            n.Matrix == cursor, $"{id} layout");
        string path = Path.Combine(game, id == "m5" ? "links" : "maps", id);
        byte[] map = File.ReadAllBytes(Path.Combine(path, "map.bin"));
        Require(map.Length == 112 && map.AsSpan(0, 4).SequenceEqual("WLD1"u8) &&
            map.AsSpan(8, 24).SequenceEqual(bytes.AsSpan(p + 32, 24)) && n.Scale > 0, $"{id} projection");
        string file = $"roads{mode}.bin";
        string alt = Path.Combine(path, "winter", file);
        bool useWinter = false;
        string descriptor = Path.Combine(path, "seasons.bin");
        if (File.Exists(descriptor))
        {
            Require(new FileInfo(descriptor).Length == 28, $"{id} season descriptor size");
            byte[] seasons = File.ReadAllBytes(descriptor);
            Require(seasons.Length == 28 && seasons.AsSpan(0, 4).SequenceEqual("SEAS"u8),
                $"{id} season descriptor");
            for (int i = 0; i < 6; i++)
            {
                int roadBytes = BinaryPrimitives.ReadInt32LittleEndian(seasons.AsSpan(4 + 4 * i));
                Require(roadBytes >= 32 || (i >= 3 && roadBytes == 0), $"{id} invalid road size in SEAS");
            }
            int profile = mode == 1 ? 0 : mode == 2 ? 1 : 2;
            uint standard = BinaryPrimitives.ReadUInt32LittleEndian(seasons.AsSpan(4 + 4 * profile));
            uint alternate = BinaryPrimitives.ReadUInt32LittleEndian(seasons.AsSpan(16 + 4 * profile));
            Require(standard > 0 && standard == new FileInfo(Path.Combine(path, file)).Length,
                $"{id} base road size");
            if (winter && alternate != 0)
            {
                Require(File.Exists(alt) && alternate == new FileInfo(alt).Length, $"{id} winter road size");
                useWinter = true;
            }
        }
        if (useWinter) winterRoads++;
        using var road = new BinaryReader(File.OpenRead(useWinter ? alt : Path.Combine(path, file)));
        Require(road.ReadBytes(4).AsSpan().SequenceEqual("MCZ2"u8) && road.ReadInt32() == 1 &&
            road.ReadInt32() == mode && road.BaseStream.Length == Int(p + 56), $"{id} road file");
        int vertices = road.ReadInt32(), begin = road.ReadInt32(), size = road.ReadInt32();
        Require(begin == Int(p + 60) && vertices > 0 && size >= begin + vertices * 12L, $"{id} road index");
        if (options != 0)
            CheckOptions(Path.Combine(useWinter ? Path.Combine(path, "winter") : path, $"opt{mode}.bin"),
                begin, size, Int(p + 56));
        bool Vertex(int v) => v >= begin && v <= size - 12 && (v - begin) % 12 == 0;
        foreach (int i in n.Ports)
        {
            Port port = ports[i];
            port.Region = group;
            Require(Vertex(port.Vertex), $"{id} port {i} vertex");
            if (port.Ferry != 0)
            {
                Require(port.X == Math.Round((port.Lon - n.Lon) * n.Scale) &&
                    port.Y == Math.Round((n.Lat - port.Lat) * 111320), $"{id} ferry port {i} projection");
            }
            else
            {
                port.Lon = n.Lon + port.X / n.Scale;
                port.Lat = n.Lat - port.Y / 111320.0;
            }
        }

        // Join by common CH vertex. Only the current network's forward index
        // needs to be held; backward labels are consumed in their stored order.
        var expected = new uint[n.Count * n.Count];
        Array.Fill(expected, Missing);
        cursor += expected.Length * 8;
        var index = new Dictionary<int, List<(int Row, uint Cost)>>();
        for (int direction = 0; direction < 2; direction++)
        {
            int offset = Int(p + 76 + 8 * direction), count = Int(p + 80 + 8 * direction);
            Require(offset == cursor && count >= n.Count && cursor + count * 12L <= bytes.Length,
                $"{id} label range");
            if (direction == 0) n.Forward = count;
            else n.Backward = count;
            int previous = 0, last = -1;
            var seeds = new int[n.Count];
            for (int j = 0; j < count; j++, cursor += 12)
            {
                int hub = Int(cursor), col = Int(cursor + 4);
                uint cost = UInt(cursor + 8);
                Require(Vertex(hub) && cost != Missing && col >= 0 && col < n.Count &&
                    (hub > previous || hub == previous && col > last), "invalid or unsorted label");
                previous = hub;
                last = col;
                if (cost == 0)
                {
                    Require(hub == ports[n.First + col].Vertex, "label origin");
                    seeds[col]++;
                }
                if (direction == 0)
                {
                    if (!index.TryGetValue(hub, out var labels)) index.Add(hub, labels = []);
                    labels.Add((col, cost));
                }
                else if (index.TryGetValue(hub, out var labels))
                {
                    foreach (var (row, distance) in labels)
                    {
                        int k = row * n.Count + col;
                        if ((ulong)distance + cost < expected[k]) expected[k] = distance + cost;
                    }
                }
            }
            Require(seeds.All(v => v == 1), $"{id} missing label origins");
        }
        for (int k = 0; k < expected.Length; k++)
        {
            uint cost = UInt(n.Matrix + 8 * k), dm = UInt(n.Matrix + 8 * k + 4);
            bool same = ports[n.First + k / n.Count].Vertex == ports[n.First + k % n.Count].Vertex;
            if (cost != expected[k] || (cost == 0) != same || (cost == Missing ? dm != 0 : dm > cost))
                throw new InvalidDataException($"{id} inconsistent matrix entry [{k / n.Count},{k % n.Count}]");
            if (cost != Missing) n.Reachable++;
        }
        return n;
    }

    void CheckPeer(int i)
    {
        Port a = ports[i], b = ports[a.Peer];
        Require(b.Peer == i && b.Ferry == a.Ferry, $"asymmetric peer {i}");
        if (a.Ferry != 0 || a.Peer < i) return;
        var left = networks[a.Region];
        var right = networks[b.Region];
        // Each stored coordinate is rounded independently to a whole metre.
        double delta = Math.Abs(a.Lon - b.Lon);
        Require(a.Region != b.Region && Math.Abs(a.Lat - b.Lat) * 111320 <= 1.00001 &&
            Math.Min(delta, Math.Abs(delta - 360)) <= .50001 / left.Scale + .50001 / right.Scale,
            $"port {i} and {a.Peer} do not coincide");
        if (delta <= 180) return;
        Require(a.X == Math.Round((Math.CopySign(180, a.Lon) - left.Lon) * left.Scale) &&
            b.X == Math.Round((Math.CopySign(180, b.Lon) - right.Lon) * right.Scale),
            $"port {i} not on the antimeridian");
        seam.Add($"{left.Id}\t{right.Id}\t{i}\t{a.Peer}\t{a.Lat:F7}\t{a.Lon:F7}\t{b.Lat:F7}\t{b.Lon:F7}");
    }

    bool[] Reach(int seed, bool reverse)
    {
        var seen = new bool[ports.Length];
        var queue = new Queue<int>();
        void Visit(int i)
        {
            if (seen[i]) return;
            seen[i] = true;
            queue.Enqueue(i);
        }
        Visit(seed);
        while (queue.TryDequeue(out int current))
        {
            Port p = ports[current];
            if ((reverse ? ports[p.Peer] : p).Outbound) Visit(p.Peer);
            var n = networks[p.Region];
            int row = current - n.First;
            for (int col = 0; col < n.Count; col++)
            {
                int k = reverse ? col * n.Count + row : row * n.Count + col;
                if (UInt(n.Matrix + 8 * k) != Missing) Visit(n.First + col);
            }
        }
        return seen;
    }

    public void Report(string directory)
    {
        var root = networks.FirstOrDefault(n => n.Id == "m5" && n.Count > 0) ?? networks.MaxBy(n => n.Count);
        int seed = root.Ports.MaxBy(i => Enumerable.Range(0, root.Count).Count(col =>
            UInt(root.Matrix + 8 * ((i - root.First) * root.Count + col)) != Missing));
        var from = Reach(seed, false);
        var to = Reach(seed, true);
        bool Both(int i) => from[i] && to[i];
        var isolated = networks.Where(n => !n.Ports.Any(Both)).Select(n => n.Id).ToArray();
        string Name(int i) => networks[ports[i].Region].Id;
        StreamWriter Open(string name) => new(Path.Combine(directory, $"{name}{mode}.tsv"));

        using var check = Open("check");
        check.WriteLine("network\tports\tconnected_both_directions\tpairs_ok\tpairs_total\tforward\tbackward\treachable_from_root\tcan_return_to_root\tferry_ports");
        foreach (var n in networks)
            check.WriteLine($"{n.Id}\t{n.Count}\t{n.Ports.Count(Both)}\t{n.Reachable}\t{n.Count * n.Count}" +
                $"\t{n.Forward}\t{n.Backward}\t{n.Ports.Count(i => from[i])}\t{n.Ports.Count(i => to[i])}" +
                $"\t{n.Ports.Count(i => ports[i].Ferry != 0)}");

        using var water = Open("ferries");
        water.WriteLine("id\ta\tb\tfrom\tto\tlatA\tlonA\tlatB\tlonB\tdm\tab\tba\tflags\tpoints\tfrom_root_a\tto_root_a\tfrom_root_b\tto_root_b");
        for (int i = 0; i < ferries.Length; i++)
        {
            Ferry f = ferries[i];
            Port a = ports[f.A], b = ports[f.B];
            water.WriteLine($"{i + 1}\t{Name(f.A)}\t{Name(f.B)}\t{f.A}\t{f.B}" +
                $"\t{a.Lat:F7}\t{a.Lon:F7}\t{b.Lat:F7}\t{b.Lon:F7}" +
                $"\t{f.Dm}\t{f.Forward}\t{f.Reverse}\t{f.Flags}\t{f.Points}" +
                $"\t{from[f.A]}\t{to[f.A]}\t{from[f.B]}\t{to[f.B]}");
        }

        using var dateline = Open("dateline");
        dateline.WriteLine("a\tb\tfrom\tto\tlatA\tlonA\tlatB\tlonB");
        foreach (string line in seam) dateline.WriteLine(line);
        using var pairs = Open("pairs");
        pairs.WriteLine("a\tb\tlinks\tboth_directions_from_root");
        var edges = Enumerable.Range(0, ports.Length).Where(i => i < ports[i].Peer);
        foreach (var pair in edges.GroupBy(i => (A: Name(i), B: Name(ports[i].Peer))))
            pairs.WriteLine($"{pair.Key.A}\t{pair.Key.B}\t{pair.Count()}\t{pair.Count(i => Both(i) && Both(ports[i].Peer))}");

        if (winter)
            Console.WriteLine($"Mode {mode} winter road files {winterRoads}, shared {networks.Length - winterRoads}");
        Console.WriteLine($"Mode {mode} BDR{(version2 ? 2 : 1)} ferries {ferries.Length}, " +
            $"forward-only {ferries.Count(f => f.Reverse == Missing)}, backward-only {ferries.Count(f => f.Forward == Missing)}, " +
            $"seasonal {ferries.Count(f => f.Flags != 0)}, antimeridian {seam.Count}");
        Console.WriteLine($"Verified {ports.Length} ports, {networks.Sum(n => n.Count * n.Count)} matrix cells " +
            $"({networks.Sum(n => n.Reachable)} reachable), {networks.Sum(n => n.Forward)}+{networks.Sum(n => n.Backward)} labels. " +
            $"{root.Id} core {networks.Length - isolated.Length} regions, {Enumerable.Range(0, ports.Length).Count(Both)} ports.");
        Console.WriteLine("Unconnected regions: " + string.Join(", ", isolated));
    }
}
