using System.Buffers.Binary;
using System.IO.Compression;
using System.Text;

namespace Maps;

// OSM PBF snapshots for re-import. Keep object IDs, coordinates and tags,
// member order, roles and source timestamp. Edit histories are not needed.
internal sealed class PbfWriter : IDisposable
{
    private sealed class Buffer : MemoryStream
    {
        public static long Signed(long n) => (n << 1) ^ (n >> 63);
        public void Var(long n)
        {
            ulong v = (ulong)n;
            while (v >= 128) { WriteByte((byte)(v | 128)); v >>= 7; }
            WriteByte((byte)v);
        }
        public void Number(int key, long n) { Var(key << 3); Var(n); }
        private void Bytes(int key, ReadOnlySpan<byte> data)
        {
            Var(key << 3 | 2);
            Var(data.Length);
            Write(data);
        }
        public void Text(int key, string text) => Bytes(key, Encoding.UTF8.GetBytes(text));
        public void Put(int key, Buffer data)
        {
            if (data.Length > 0) Bytes(key, data.GetBuffer().AsSpan(0, (int)data.Length));
            data.SetLength(0);
        }
        public void Block(Stream file, string kind)
        {
            if (Length >= 32 << 20) throw new InvalidDataException("Слишком большой объект OSM PBF.");
            using var blob = new Buffer();
            using var header = new Buffer();
            using var compressed = new Buffer();
            using (var z = new ZLibStream(compressed, CompressionLevel.Fastest, true)) WriteTo(z);
            blob.Number(2, Length);
            blob.Put(3, compressed);
            header.Text(1, kind);
            header.Number(3, blob.Length);
            Span<byte> size = stackalloc byte[4];
            BinaryPrimitives.WriteInt32BigEndian(size, (int)header.Length);
            file.Write(size);
            header.WriteTo(file);
            blob.WriteTo(file);
            SetLength(0);
        }
    }

    private readonly FileStream file;
    private readonly Dictionary<string,int> ids = new();
    private readonly Buffer strings = new(), data = new(), group = new(), item = new(), packed = new();
    private readonly Buffer nodeIds = new(), lats = new(), lons = new(), tags = new();
    private long previous, lat, lon;
    private int count, kind;

    public PbfWriter(string path, PbfHeader bounds)
    {
        item.Number(1, Buffer.Signed((long)Math.Round(bounds.West * 1e9)));
        item.Number(2, Buffer.Signed((long)Math.Round(bounds.East * 1e9)));
        item.Number(3, Buffer.Signed((long)Math.Round(bounds.North * 1e9)));
        item.Number(4, Buffer.Signed((long)Math.Round(bounds.South * 1e9)));
        data.Put(1, item);
        data.Text(4, "OsmSchema-V0.6");
        data.Text(4, "DenseNodes");
        data.Text(16, "PSP Map Export");
        if (bounds.Timestamp != "")
            data.Number(32, DateTimeOffset.Parse(bounds.Timestamp).ToUnixTimeSeconds());
        file = new FileStream(path, FileMode.CreateNew, FileAccess.Write, FileShare.None);
        try { data.Block(file, "OSMHeader"); }
        catch { file.Dispose(); throw; }
    }

    private int Index(string s)
    {
        if (ids.TryGetValue(s, out int id)) return id;
        strings.Text(1, s);
        return ids[s] = ids.Count;
    }

    private void Start(int type)
    {
        if (kind != type || count == 8000 || group.Length + strings.Length + tags.Length >= 4 << 20)
            Flush();
        if (count++ == 0) Index("");
        kind = type;
    }

    private void Flush()
    {
        if (count == 0) return;
        if (kind == 2)
        {
            item.Put(1, nodeIds);
            item.Put(8, lats);
            item.Put(9, lons);
            item.Put(10, tags);
            group.Put(2, item);
            previous = lat = lon = 0;
        }
        data.Put(1, strings);
        data.Put(2, group);
        data.Block(file, "OSMData");
        ids.Clear();
        count = 0;
    }

    private static void Delta(Buffer destination, long next, ref long last)
    {
        destination.Var(Buffer.Signed(next - last));
        last = next;
    }

    public void Node(OsmNode n)
    {
        Start(2);
        Delta(nodeIds, n.Id, ref previous);
        Delta(lats, (long)Math.Round(n.Lat * 1e7), ref lat);
        Delta(lons, (long)Math.Round(n.Lon * 1e7), ref lon);
        foreach (var t in n.Tags) { tags.Var(Index(t.Key)); tags.Var(Index(t.Value)); }
        tags.Var(0);
    }

    private void Entity(long id, Dictionary<string,string> values)
    {
        item.Number(1, id);
        foreach (var key in values.Keys) packed.Var(Index(key));
        item.Put(2, packed);
        foreach (var v in values.Values) packed.Var(Index(v));
        item.Put(3, packed);
    }

    public void Way(OsmWay w)
    {
        Start(3);
        Entity(w.Id, w.Tags);
        long last = 0;
        foreach (var p in w.Nodes) Delta(packed, p.Id, ref last);
        item.Put(8, packed);
        group.Put(3, item);
    }

    public void Relation(OsmRelation r)
    {
        Start(4);
        Entity(r.Id, r.Tags);
        foreach (var m in r.Members) packed.Var(Index(m.Role));
        item.Put(8, packed);
        long last = 0;
        foreach (var m in r.Members) Delta(packed, m.Id, ref last);
        item.Put(9, packed);
        foreach (var m in r.Members) packed.Var("nwr".IndexOf(m.Type));
        item.Put(10, packed);
        group.Put(4, item);
    }

    public void Dispose()
    {
        try { Flush(); }
        finally { file.Dispose(); }
    }
}
