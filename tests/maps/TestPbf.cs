using System.Buffers.Binary;
using System.Text;

namespace Maps;

// Tiny uncompressed OSM files for the tests. Real regional extracts exercise
// zlib and DenseNodes, while these fixtures use ordinary nodes and no bbox.
internal sealed class TestPbf : MemoryStream
{
    private void Number(long n)
    {
        ulong value = (ulong)n;
        while (value >= 128)
        {
            WriteByte((byte)(value | 128));
            value >>= 7;
        }
        WriteByte((byte)value);
    }

    private static long Signed(long n) => (n << 1) ^ (n >> 63);
    private void Integer(int field, long n) { Number(field << 3); Number(n); }
    private void Bytes(int field, byte[] bytes)
    {
        Number(field << 3 | 2);
        Number(bytes.Length);
        Write(bytes);
    }
    private void Message(int field, TestPbf item) => Bytes(field, item.ToArray());
    private void Packed(int field, IEnumerable<long> numbers)
    {
        using var pack = new TestPbf();
        foreach (var n in numbers) pack.Number(n);
        if (pack.Length != 0) Message(field, pack);
    }
    private static IEnumerable<long> Deltas(IEnumerable<long> values)
    {
        long last = 0;
        foreach (long n in values) { yield return Signed(n - last); last = n; }
    }

    private void Block(Stream file, string name)
    {
        using var blob = new TestPbf();
        using var header = new TestPbf();
        blob.Message(1, this);
        header.Bytes(1, Encoding.ASCII.GetBytes(name));
        header.Integer(3, blob.Length);
        Span<byte> size = stackalloc byte[4];
        BinaryPrimitives.WriteInt32BigEndian(size, (int)header.Length);
        file.Write(size);
        header.WriteTo(file);
        blob.WriteTo(file);
    }

    public static void Write(string path, OsmNode[] nodes, OsmWay[] ways, OsmRelation[] relations = null)
    {
        using var file = File.Create(path);
        using var header = new TestPbf();
        header.Bytes(4, "OsmSchema-V0.6"u8.ToArray());
        header.Block(file, "OSMHeader");
        var strings = new Dictionary<string,long>();
        using var table = new TestPbf();
        long Index(string text)
        {
            if (strings.TryGetValue(text, out long i)) return i;
            table.Bytes(1, Encoding.UTF8.GetBytes(text));
            return strings[text] = strings.Count;
        }
        Index("");
        TestPbf Entity(long id, Dictionary<string,string> tags)
        {
            var item = new TestPbf();
            item.Integer(1, id);
            item.Packed(2, tags.Keys.Select(Index));
            item.Packed(3, tags.Values.Select(Index));
            return item;
        }

        using var data = new TestPbf();
        using var points = new TestPbf();
        using var lines = new TestPbf();
        using var groups = new TestPbf();
        foreach (var node in nodes)
        {
            using var item = Entity(Signed(node.Id), node.Tags);
            item.Integer(8, Signed((long)Math.Round(node.Lat * 1e7)));
            item.Integer(9, Signed((long)Math.Round(node.Lon * 1e7)));
            points.Message(1, item);
        }
        foreach (var way in ways)
        {
            using var item = Entity(way.Id, way.Tags);
            item.Packed(8, Deltas(way.Nodes.Select(p => p.Id)));
            lines.Message(3, item);
        }
        foreach (var rel in relations ?? [])
        {
            using var item = Entity(rel.Id, rel.Tags);
            item.Packed(8, rel.Members.Select(m => Index(m.Role)));
            item.Packed(9, Deltas(rel.Members.Select(m => m.Id)));
            item.Packed(10, rel.Members.Select(m => (long)"nwr".IndexOf(m.Type)));
            groups.Message(4, item);
        }
        data.Message(1, table);
        data.Message(2, points);
        data.Message(2, lines);
        data.Message(2, groups);
        data.Block(file, "OSMData");
    }
}
