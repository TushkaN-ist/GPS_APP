using System.Buffers.Binary;
using System.IO.Compression;
using System.Text;
using K4os.Compression.LZ4;

namespace Maps;

// OSM Binary schema: https://github.com/openstreetmap/OSM-binary/tree/master/osmpbf
// Each block owns its string table and delta streams. Never buffer the whole input.
internal ref struct Wire(ReadOnlySpan<byte> bytes)
{
    private ReadOnlySpan<byte> rest = bytes;
    public ReadOnlySpan<byte> Data { get; private set; }
    public long Number { get; private set; }
    public bool More => !rest.IsEmpty;
    public long Signed => ZigZag(Number);
    public string Text => Encoding.UTF8.GetString(Data);
    private static long ZigZag(long n) => (long)((ulong)n >> 1) ^ -(n & 1);
    public long Delta() => ZigZag(Varint());

    public long Varint()
    {
        ulong result = 0;
        for (int shift = 0; shift < 64 && More; shift += 7)
        {
            byte b = rest[0];
            rest = rest[1..];
            if (shift == 63 && b > 1) break;
            result |= (ulong)(b & 127) << shift;
            if (b < 128) return (long)result;
        }
        throw new InvalidDataException("Повреждено число protobuf.");
    }

    public bool Next(out int field)
    {
        field = 0;
        if (!More) return false;
        long key = Varint();
        if (key is < 8 or > uint.MaxValue) throw new InvalidDataException("Неверное поле protobuf.");
        field = (int)(key >> 3);
        Number = 0;
        Data = default;
        if ((key & 7) == 0) { Number = Varint(); return true; }
        int size = (key & 7) switch
        {
            1 => 8, 2 => checked((int)Varint()), 5 => 4,
            _ => throw new InvalidDataException("Неверный тип поля protobuf.")
        };
        if ((uint)size > rest.Length) throw new InvalidDataException("Обрыв блока protobuf.");
        Data = rest[..size];
        rest = rest[size..];
        return true;
    }
}

internal sealed record PbfHeader(string Timestamp, double West, double East, double South, double North)
{
    public bool HasBounds => West >= -180 && East <= 180 && South >= -90 && North <= 90 &&
                             West <= East && South <= North;
}

internal sealed class PbfReader(string path) : IDisposable
{
    private const int MaxBlock = 32 * 1024 * 1024;
    private readonly FileStream stream = new(path, FileMode.Open, FileAccess.Read, FileShare.Read,
                                            128 * 1024, FileOptions.SequentialScan);
    private byte[] header = new byte[65536], blob = [], raw = [];
    public void Dispose() => stream.Dispose();

    public bool Read(out string type, out ReadOnlySpan<byte> data)
    {
        type = null;
        data = default;
        if (stream.Position == stream.Length) return false;
        stream.ReadExactly(header.AsSpan(0, 4));
        int size = BinaryPrimitives.ReadInt32BigEndian(header);
        if (size <= 0 || size >= header.Length) throw new InvalidDataException("Неверный заголовок OSM PBF.");
        stream.ReadExactly(header.AsSpan(0, size));
        var h = new Wire(header.AsSpan(0, size));
        int length = 0;
        while (h.Next(out int f))
        {
            if (f == 1) type = h.Text;
            if (f == 3) length = checked((int)h.Number);
        }
        if (type == null || length is <= 0 or > MaxBlock) throw new InvalidDataException("Неверная длина блока PBF.");
        if (blob.Length < length) blob = new byte[Math.Min(MaxBlock, length * 2)];
        stream.ReadExactly(blob.AsSpan(0, length));
        var b = new Wire(blob.AsSpan(0, length));
        int codec = 0, expected = 0;
        ReadOnlySpan<byte> packed = default;
        while (b.Next(out int f))
        {
            if (f == 2) expected = checked((int)b.Number);
            if (f is 1 or 3 or 4 or 5 or 6 or 7) { codec = f; packed = b.Data; }
        }
        if (codec == 1) { data = packed; return true; }
        if (expected is <= 0 or > MaxBlock) throw new InvalidDataException("Неверный размер данных PBF.");
        if (raw.Length < expected) raw = new byte[Math.Min(MaxBlock, expected * 2)];
        if (codec == 3)
        {
            if (!blob.AsSpan().Overlaps(packed, out int offset)) throw new InvalidDataException("Пустой блок zlib.");
            using var source = new MemoryStream(blob, offset, packed.Length, false);
            using var z = new ZLibStream(source, CompressionMode.Decompress);
            z.ReadExactly(raw.AsSpan(0, expected));
            if (z.ReadByte() != -1) throw new InvalidDataException("Лишние данные в блоке PBF.");
        }
        else if (codec == 6)
        {
            if (LZ4Codec.Decode(packed, raw.AsSpan(0, expected)) != expected)
                throw new InvalidDataException("Неверный размер блока LZ4.");
        }
        else throw new InvalidDataException("Используйте PBF без сжатия, с zlib или LZ4.");
        data = raw.AsSpan(0, expected);
        return true;
    }

    public PbfHeader Header()
    {
        if (!Read(out string type, out var block) || type != "OSMHeader")
            throw new InvalidDataException("В файле нет заголовка OSMHeader.");
        var h = new Wire(block);
        double west = double.NaN, east = double.NaN, south = double.NaN, north = double.NaN;
        string time = "";
        while (h.Next(out int f))
        {
            if (f == 1)
            {
                var bounds = new Wire(h.Data);
                while (bounds.Next(out int side))
                {
                    double value = bounds.Signed / 1e9;
                    switch (side)
                    {
                        case 1: west = value; break;
                        case 2: east = value; break;
                        case 3: north = value; break;
                        case 4: south = value; break;
                    }
                }
            }
            if (f == 4 && h.Text is not ("OsmSchema-V0.6" or "DenseNodes" or "LocationsOnWays" or "Sort.Type_then_ID"))
                throw new InvalidDataException($"Неподдерживаемое расширение OSM PBF: {h.Text}");
            if (f == 32)
                time = DateTimeOffset.FromUnixTimeSeconds(h.Number).UtcDateTime.ToString("yyyy-MM-dd'T'HH:mm:ss'Z'");
        }
        return new(time, west, east, south, north);
    }
}
