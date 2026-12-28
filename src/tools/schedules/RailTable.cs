#nullable enable
using System.Text;

sealed partial class Feed
{
    sealed record StationCall(Stop Stop, ushort Flags, uint Metres, uint Seconds);
    sealed record Link(Service Service, byte Flags, StationCall[] Calls);
    sealed class RailTable
    {
        public readonly List<Link> Lines = [];
        public static RailTable Load(string path)
        {
            using var r = new BinaryReader(File.OpenRead(path));
            if (!r.ReadBytes(4).AsSpan().SequenceEqual("TRN1"u8) || r.ReadInt32() != 1)
                throw new InvalidDataException("Expected TRN1");
            int count = r.ReadInt32(), lines = r.ReadInt32(), calls = r.ReadInt32(), size = r.ReadInt32();
            if (count is <= 0 or > 65535 || lines is <= 0 or > 65535 || calls is <= 0 or > 1000000 ||
                size <= 0 || r.BaseStream.Length != 24 + 12 * count + 16 * lines + 12 * calls + (long)size ||
                r.BaseStream.Length > 16 * 1024 * 1024 + 24) throw new InvalidDataException("Invalid TRN1 dimensions");
            r.BaseStream.Position = r.BaseStream.Length - size;
            byte[] names = r.ReadBytes(size);
            string Name()
            {
                int start = r.ReadInt32();
                int end = Array.IndexOf(names, (byte)0, start);
                if (end <= start || end - start > 95) throw new InvalidDataException("Invalid name");
                return Encoding.UTF8.GetString(names, start, end - start);
            }
            r.BaseStream.Position = 24;
            var stations = new Stop[count];
            for (int i = 0; i < count; i++) stations[i] = new(r.ReadInt32(), r.ReadInt32(), Name(), "osm" + i);
            var table = new RailTable();
            int at = 0;
            for (int i = 0; i < lines; i++)
            {
                if (r.ReadInt32() != at) throw new InvalidDataException("Invalid line index");
                int n = r.ReadUInt16(); byte kind = r.ReadByte(), flags = r.ReadByte();
                if (n < 2 || at + n > calls || kind is 0 or > 5 || flags > 15) throw new InvalidDataException("Invalid line");
                var label = Name();
                table.Lines.Add(new(new(r.ReadUInt32(), label, kind), flags, new StationCall[n]));
                at += n;
            }
            if (at != calls) throw new InvalidDataException("Invalid call count");
            foreach (var line in table.Lines)
            {
                for (int i = 0; i < line.Calls.Length; i++)
                {
                    var c = new StationCall(stations[r.ReadUInt16()], r.ReadUInt16(), r.ReadUInt32(), r.ReadUInt32());
                    if (c.Flags > 7 || c.Metres > 2000000 || c.Seconds > 86400 ||
                        i + 1 < line.Calls.Length && (c.Metres == 0 || c.Seconds == 0)) throw new InvalidDataException("Invalid call");
                    line.Calls[i] = c;
                }
            }
            return table;
        }

        // The OSM ref alone is ambiguous: Moscow and the oblast reuse many numbers.
        // When PBF inputs are supplied, replace this operator network as a whole,
        // including short turns, renumbered lines and temporary tram replacements.
        public void RemoveCityServices(string[] paths)
        {
#if WITH_OSM
            var ids = Lines.Where(l => l.Service.Kind >= 3).Select(l => (long)l.Service.Id).ToHashSet();
            var city = new HashSet<long>();
            foreach (var file in paths)
                Maps.Osm.Read(file, locations: false, relationIds: ids, relation: rel =>
                {
                    if (rel.Tags.GetValueOrDefault("network") == "Московский транспорт" &&
                        rel.Tags.GetValueOrDefault("route") is "tram" or "bus" or "trolleybus") city.Add(rel.Id);
                });
            if (city.Count == 0) throw new InvalidDataException("No matching Moscow transport relations in input PBF");
            int replaced = Lines.RemoveAll(l => l.Service.Kind >= 3 && city.Contains(l.Service.Id));
            Console.WriteLine($"moscow_osm_relations={city.Count} replaced_city_patterns={replaced}");
#else
            throw new InvalidOperationException("For PBF inputs build with -p:WithOsm=true");
#endif
        }

        public void RemoveDuplicates(List<ScheduledLine> scheduled)
        {
            static (int, string) Key(Service l) => (l.Kind, l.Label.Trim().ToLowerInvariant().Replace(" ", ""));
            var index = scheduled.GroupBy(l => Key(l.Service)).ToDictionary(g => g.Key, g => g.SelectMany(l => l.Stops).Distinct().ToArray());
            int removed = Lines.RemoveAll(l =>
            {
                if (!index.TryGetValue(Key(l.Service), out var candidates)) return false;
                int n = l.Calls.Count(c => candidates.Any(s => Distance(c.Stop, s) <= 125));
                return n >= 2 && n * 3 >= l.Calls.Length;
            });
            Console.WriteLine($"replaced_osm_patterns={removed} retained_osm_patterns={Lines.Count}");
        }

        public void Append(List<ScheduledLine> lines)
        {
            foreach (var l in lines)
            {
                var calls = new StationCall[l.Stops.Length];
                for (int i = 0; i < calls.Length; i++)
                {
                    int d = i + 1 < calls.Length ? Distance(l.Stops[i], l.Stops[i + 1]) : 0;
                    uint metres = (uint)Math.Round(d * (l.Service.Kind == 4 ? 1.15 : 1.20));
                    int speed = l.Service.Kind switch { 3 => 20, 4 => 18, _ => 16 };
                    uint seconds = d == 0 ? 0 : (uint)Math.Max(30, metres * 3.6 / speed);
                    calls[i] = new(l.Stops[i], (ushort)(i == 0 ? 1 : i + 1 == calls.Length ? 2 : 3), metres, seconds);
                }
                Lines.Add(new(l.Service, (byte)(l.Stops[0] == l.Stops[^1] ? 8 : 0), calls));
            }
        }

        public byte[] Serialize()
        {
            var stations = Lines.SelectMany(l => l.Calls.Select(c => c.Stop)).Distinct().ToArray();
            int count = Lines.Sum(l => l.Calls.Length);
            if (stations.Length > 65535 || Lines.Count > 65535 || count > 1000000)
                throw new InvalidDataException("TRN1 table too large");
            using var body = new MemoryStream();
            using var w = new BinaryWriter(body);
            using var text = new MemoryStream();
            var offsets = new Dictionary<string, int>();
            int Name(string s, int max)
            {
                s = s.Replace('\0', ' ').ReplaceLineEndings(" ");
                Span<byte> bytes = stackalloc byte[96];
                Encoding.UTF8.GetEncoder().Convert(s, bytes[..max], true, out _, out int n, out _);
                string value = Encoding.UTF8.GetString(bytes[..n]);
                if (n == 0) throw new InvalidDataException("Empty TRN1 name");
                if (offsets.TryGetValue(value, out var offset)) return offset;
                offset = (int)text.Position;
                text.Write(bytes[..n]); text.WriteByte(0);
                return offsets[value] = offset;
            }
            w.Write("TRN1"u8); w.Write(1); w.Write(stations.Length); w.Write(Lines.Count);
            w.Write(count); w.Write(0);
            var ids = new Dictionary<Stop, ushort>();
            foreach (var s in stations)
            {
                if (s.X is < -786432 or >= 786432 || s.Y is < -786432 or >= 786432)
                    throw new InvalidDataException("Stop outside WLD1 projection");
                ids.Add(s, checked((ushort)ids.Count));
                w.Write(s.X); w.Write(s.Y); w.Write(Name(s.Name, 95));
            }
            int at = 0;
            foreach (var l in Lines)
            {
                w.Write(at); w.Write(checked((ushort)l.Calls.Length)); w.Write(l.Service.Kind); w.Write(l.Flags);
                w.Write(Name(l.Service.Label, 47)); w.Write(l.Service.Id);
                at += l.Calls.Length;
            }
            foreach (var l in Lines)
                foreach (var c in l.Calls)
                {
                    w.Write(ids[c.Stop]); w.Write(c.Flags); w.Write(c.Metres); w.Write(c.Seconds);
                }
            text.WriteTo(body);
            if (body.Length > 16 * 1024 * 1024 + 24) throw new InvalidDataException("TRN1 exceeds 16 MiB");
            body.Position = 20; w.Write((int)text.Length);
            Console.WriteLine($"stations={stations.Length} calls={count}");
            return body.ToArray();
        }
    }

    static uint Crc(ReadOnlySpan<byte> data)
    {
        uint crc = uint.MaxValue;
        foreach (byte b in data)
        {
            crc ^= b;
            for (int j = 0; j < 8; j++) crc = (crc >> 1) ^ ((crc & 1) != 0 ? 0xedb88320u : 0u);
        }
        return ~crc;
    }

    static byte[] Timetable(byte[] map, byte[] trn, int first, Dictionary<Calendar, ushort> calendars, List<ScheduledLine> lines)
    {
        using var body = new MemoryStream();
        using var w = new BinaryWriter(body);
        w.Write("SCH1"u8); w.Write(1); w.Write(Crc(map)); w.Write(Crc(trn));
        w.Write(first + lines.Count); w.Write(first); w.Write(calendars.Count);
        int trips = lines.Sum(l => l.Runs.Count), bytes = lines.Sum(l => checked(l.Profiles.Count * l.Stops.Length));
        if (trips > 500000 || bytes > 4000000 || calendars.Count > 65535 ||
            12L * (calendars.Count + lines.Count) + 6L * trips + bytes > 4 * 1024 * 1024)
            throw new InvalidDataException("SCH1 exceeds PSP limits");
        w.Write(trips); w.Write(bytes); w.Write(0);
        foreach (var pair in calendars.OrderBy(e => e.Value))
        {
            var d = pair.Key;
            w.Write(d.First); w.Write(d.Last); w.Write(d.Mask);
        }
        int trip = 0, offset = 0;
        foreach (var l in lines)
        {
            w.Write(trip); w.Write(offset); w.Write(checked((ushort)l.Runs.Count)); w.Write(checked((ushort)l.Profiles.Count));
            trip += l.Runs.Count; offset += l.Profiles.Count * l.Stops.Length;
        }
        foreach (var l in lines)
            foreach (var r in l.Runs) { w.Write(r.Start); w.Write(r.Calendar); w.Write(r.Profile); }
        foreach (var l in lines)
            foreach (var p in l.Profiles.OrderBy(e => e.Value))
                foreach (char c in p.Key) w.Write(checked((byte)c));
        body.Position = 36;
        w.Write(Crc(body.GetBuffer().AsSpan(40, (int)body.Length - 40)));
        return body.ToArray();
    }
}
