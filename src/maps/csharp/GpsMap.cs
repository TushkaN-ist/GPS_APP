using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text;

namespace Maps;

// GPM1, little endian. Each volume starts with the same 48-byte header
// (except for index and used bytes), followed by an identical directory.
// Header: magic, u32 headerBytes / volumeIndex / volumeCount, 16-byte set ID,
// u32 entryCount / directoryCRC32 / payloadCapacity / usedPayloadBytes.
// Entry: ASCII name[64] NUL padded, u64 offset, u32 size / CRC32 (IEEE).
// Offsets are in the concatenated payloads, with no padding or compression.
// ID = SHA256(payload || directory || u32 payloadCapacity)[0..16].
internal static partial class GpsMap
{
    const int MaxVolumes = 128, MaxFiles = 2048, MaxVolumeMiB = 2047, MiB = 1 << 20;
    static readonly uint[] CrcTable = CreateTable();

    // Byte offsets in each volume's prefix. Only Index and Used vary by volume.
    static class Header
    {
        public const int Size = 48, SizeField = 4, Index = 8, Count = 12;
        public const int Id = 16, IdLength = 16, Files = 32, DirectoryCrc = 36;
        public const int Capacity = 40, Used = 44;
    }

    static class Entry
    {
        public const int Size = 80, NameBytes = 64, Offset = 64, Length = 72, Crc = 76;
    }

    static uint[] CreateTable()
    {
        var table = new uint[256];
        for (uint i = 0; i < table.Length; i++)
        {
            uint x = i;
            for (int bit = 0; bit < 8; bit++) x = (x >> 1) ^ ((x & 1) == 0 ? 0u : 0xedb88320u);
            table[i] = x;
        }
        return table;
    }

    static uint Update(uint crc, ReadOnlySpan<byte> bytes)
    {
        foreach (byte value in bytes) crc = CrcTable[(byte)(crc ^ value)] ^ (crc >> 8);
        return crc;
    }

    static string First(string file)
    {
        if ((!IsTimetable(file) && !Path.GetExtension(file).Equals(".gpsmap", StringComparison.OrdinalIgnoreCase)) ||
            Path.GetFileNameWithoutExtension(file).Length == 0)
            throw new ArgumentException("Укажите первый том с расширением .gpsmap или .gpsdata.");
        return Path.GetFullPath(file);
    }

    static string Part(string first, int index) => index == 0 ? first : $"{first}.{index + 1:000}";
    static void Set(byte[] bytes, int at, int value) => BinaryPrimitives.WriteInt32LittleEndian(bytes.AsSpan(at), value);
    static int Get(byte[] bytes, int at) => BinaryPrimitives.ReadInt32LittleEndian(bytes.AsSpan(at));
    static void Check(bool ok, string detail)
    {
        if (!ok) throw new InvalidDataException("Ошибка GPM1. " + detail);
    }

    static int VolumeCount(long total, int capacity) => (int)((total + capacity - 1) / capacity);
    static uint DirectoryCrc(byte[] prefix) => ~Update(uint.MaxValue, prefix.AsSpan(Header.Size));

    static void SetVolume(byte[] prefix, int index, long total)
    {
        int capacity = Get(prefix, Header.Capacity);
        Set(prefix, Header.Index, index);
        Set(prefix, Header.Used, (int)Math.Min(capacity, total - (long)index * capacity));
    }

    static byte[] Identifier(IncrementalHash hash, byte[] prefix)
    {
        hash.AppendData(prefix.AsSpan(Header.Size));
        hash.AppendData(prefix.AsSpan(Header.Capacity, sizeof(int)));
        return hash.GetHashAndReset()[..Header.IdLength];
    }

    // Leave the prefix empty until all CRCs are known, then populate it
    // without rereading the data. A file may span multiple volumes.
    static void WritePayload((string Name, FileInfo File)[] files, string temp, byte[] prefix,
        long total, Action<long, long> progress)
    {
        int capacity = Get(prefix, Header.Capacity);
        using var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        var buffer = new byte[MiB];
        long written = 0;
        int volume = 0;
        FileStream output = null;
        progress?.Invoke(0, total);
        try
        {
            for (int i = 0; i < files.Length; i++)
            {
                var (name, file) = files[i];
                int at = Header.Size + Entry.Size * i;
                Encoding.ASCII.GetBytes(name, prefix.AsSpan(at, Entry.NameBytes - 1));
                BinaryPrimitives.WriteInt64LittleEndian(prefix.AsSpan(at + Entry.Offset), written);
                int left = (int)file.Length;
                Set(prefix, at + Entry.Length, left);
                using var input = file.OpenRead();
                Check(input.Length == left, $"Изменился размер файла {name}.");
                if (Path.GetFileName(name) == "map.bin") CheckDescriptor(input, name);
                uint crc = uint.MaxValue;
                while (left > 0)
                {
                    if (output == null)
                    {
                        output = File.Open(Part(temp, volume++), FileMode.CreateNew, FileAccess.Write);
                        output.Position = prefix.Length;
                    }
                    int size = Math.Min(Math.Min(left, buffer.Length), capacity - (int)(written % capacity));
                    var block = buffer.AsSpan(0, size);
                    input.ReadExactly(block);
                    crc = Update(crc, block);
                    hash.AppendData(block);
                    output.Write(block);
                    written += size;
                    left -= size;
                    if (written % capacity == 0)
                    {
                        output.Dispose();
                        output = null;
                    }
                    progress?.Invoke(written, total);
                }
                BinaryPrimitives.WriteUInt32LittleEndian(prefix.AsSpan(at + Entry.Crc), ~crc);
            }
        }
        finally { output?.Dispose(); }
        Identifier(hash, prefix).CopyTo(prefix, Header.Id);
        BinaryPrimitives.WriteUInt32LittleEndian(prefix.AsSpan(Header.DirectoryCrc), DirectoryCrc(prefix));
    }

    internal static void Pack(string sourceDir, string outputFile, int volumeMiB = 1900, Action<long, long> progress = null)
    {
        if (volumeMiB is < 1 or > MaxVolumeMiB)
            throw new ArgumentOutOfRangeException(nameof(volumeMiB), $"Размер тома от 1 до {MaxVolumeMiB} МиБ.");
        string first = First(outputFile);
        var files = Sources(sourceDir, IsTimetable(first));
        long total = files.Sum(f => f.File.Length);
        var prefix = new byte[Header.Size + Entry.Size * files.Length];
        int capacity = volumeMiB * MiB - prefix.Length;
        int count = VolumeCount(total, capacity);
        Check(count <= MaxVolumes, $"Требуется больше {MaxVolumes} томов. Увеличьте размер тома.");
        "GPM1"u8.CopyTo(prefix);
        Set(prefix, Header.SizeField, Header.Size);
        Set(prefix, Header.Count, count);
        Set(prefix, Header.Files, files.Length);
        Set(prefix, Header.Capacity, capacity);

        string parent = Path.GetDirectoryName(first);
        Directory.CreateDirectory(parent);
        for (int i = 0; i < count; i++)
            if (Path.Exists(Part(first, i))) throw new IOException($"Том уже существует: {Part(first, i)}");
        string work = Path.Combine(parent, ".gpm-" + Guid.NewGuid().ToString("N"));
        string temp = Path.Combine(work, "part");
        Directory.CreateDirectory(work);
        int published = count;
        try
        {
            WritePayload(files, temp, prefix, total, progress);
            // Publish the first volume last so the catalogue never sees a
            // half-written package. File.Move rejects concurrent writers.
            for (int i = count - 1; i >= 0; i--)
            {
                SetVolume(prefix, i, total);
                using (var stream = File.Open(Part(temp, i), FileMode.Open, FileAccess.Write)) stream.Write(prefix);
                File.Move(Part(temp, i), Part(first, i));
                published = i;
            }
        }
        catch
        {
            for (int i = published; i < count; i++) File.Delete(Part(first, i));
            throw;
        }
        finally { Directory.Delete(work, true); }
    }

    static byte[] ReadDirectory(FileStream start, bool timetable, out long total)
    {
        var prefix = new byte[Header.Size];
        start.ReadExactly(prefix);
        int n = Get(prefix, Header.Files), count = Get(prefix, Header.Count), capacity = Get(prefix, Header.Capacity);
        Check(prefix.AsSpan(0, 4).SequenceEqual("GPM1"u8) && Get(prefix, Header.SizeField) == Header.Size &&
            Get(prefix, Header.Index) == 0 && count is > 0 and <= MaxVolumes && n is > 0 and <= MaxFiles, "Повреждён заголовок.");
        Array.Resize(ref prefix, Header.Size + Entry.Size * n);
        long volumeSize = (long)capacity + prefix.Length;
        Check(volumeSize is >= MiB and <= MaxVolumeMiB * MiB && volumeSize % MiB == 0, "Неверная ёмкость тома.");
        start.ReadExactly(prefix.AsSpan(Header.Size));
        Check(DirectoryCrc(prefix) == BinaryPrimitives.ReadUInt32LittleEndian(prefix.AsSpan(Header.DirectoryCrc)),
            "Не совпала контрольная сумма каталога.");

        total = 0;
        var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        for (int at = Header.Size; at < prefix.Length; at += Entry.Size)
        {
            var raw = prefix.AsSpan(at, Entry.NameBytes);
            int length = raw.IndexOf((byte)0);
            Check(length > 0 && !raw[length..].ContainsAnyExcept((byte)0), "Неверное имя файла.");
            string name = Encoding.ASCII.GetString(raw[..length]);
            Check(Names.TryGetValue(name, out string canonical) && name == canonical && names.Add(name),
                "Неизвестное или повторяющееся имя файла.");
            int size = Get(prefix, at + Entry.Length);
            Check(size > 0 && BinaryPrimitives.ReadInt64LittleEndian(prefix.AsSpan(at + Entry.Offset)) == total, name);
            total += size;
        }
        Check(HasContent(names, timetable) && count == VolumeCount(total, capacity),
            "Неверное содержимое каталога.");

        return prefix;
    }

    internal static void Verify(string firstFile)
    {
        string first = First(firstFile);
        using var start = File.OpenRead(first);
        var prefix = ReadDirectory(start, IsTimetable(first), out long total);
        int count = Get(prefix, Header.Count);
        using var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        var buffer = new byte[MiB];
        int entry = Header.Size, left = Get(prefix, Header.Size + Entry.Length);
        uint crc = uint.MaxValue;
        for (int i = 0; i < count; i++)
        {
            using var next = i == 0 ? null : File.OpenRead(Part(first, i));
            var input = next ?? start;
            if (i == 0) input.Position = 0;
            SetVolume(prefix, i, total);
            int remaining = Get(prefix, Header.Used);
            var copy = buffer.AsSpan(0, prefix.Length);
            input.ReadExactly(copy);
            Check(copy.SequenceEqual(prefix) && input.Length == prefix.Length + remaining, $"Неверный том {i+1}.");
            while (remaining > 0)
            {
                var block = buffer.AsSpan(0, Math.Min(Math.Min(left, remaining), buffer.Length));
                input.ReadExactly(block);
                hash.AppendData(block);
                crc = Update(crc, block);
                remaining -= block.Length;
                left -= block.Length;
                if (left != 0) continue;
                Check(~crc == BinaryPrimitives.ReadUInt32LittleEndian(prefix.AsSpan(entry + Entry.Crc)),
                    $"Не совпала контрольная сумма файла №{1 + (entry - Header.Size) / Entry.Size}.");
                entry += Entry.Size;
                if (entry < prefix.Length) left = Get(prefix, entry + Entry.Length);
                crc = uint.MaxValue;
            }
        }
        Check(Identifier(hash, prefix).AsSpan().SequenceEqual(prefix.AsSpan(Header.Id, Header.IdLength)),
            "Неверный идентификатор комплекта.");
    }
}
