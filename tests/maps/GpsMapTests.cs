using System.Security.Cryptography;
using System.Text;

namespace Maps;

internal static class GpsMapTests
{
    const int MiB = 1 << 20;

    static void Check(bool ok)
    {
        if (!ok) throw new InvalidDataException("GPM1 test failed.");
    }

    static void Reject(Action run)
    {
        try { run(); }
        catch (Exception ex) when (ex is IOException or ArgumentException or InvalidDataException) { return; }
        throw new InvalidDataException("Accepted an invalid GPM1 package.");
    }

    static IEnumerable<string> Names(byte[] data)
    {
        for (int i = 0; i < BitConverter.ToInt32(data, 32); i++)
            yield return Encoding.ASCII.GetString(data, 48 + i*80, 64).TrimEnd('\0');
    }

    internal static void Run()
    {
        var work = Directory.CreateTempSubdirectory("GPS карты ");
        try
        {
            string PathIn(string name) => Path.Combine(work.FullName, name);
            void Save(string name, byte[] bytes)
            {
                string path = PathIn(name);
                Directory.CreateDirectory(Path.GetDirectoryName(path));
                File.WriteAllBytes(path, bytes);
            }

            string source = PathIn("Карта"), first = PathIn("a.gpsmap"), second = first + ".002";
            byte[] data = new byte[2*MiB+31];
            new Random(900).NextBytes(data);
            Save("Карта/map.bin", data);
            Save("Карта/places.bin", [0]);
            Save("Карта/gps_last.bin", [0]);
            Save("Карта/assets/settings.ini", [0]);
            Save("Карта/winter/copy.bin", [0]);
            Save("Карта/tiles.trk", "123456789"u8.ToArray());
            long done = -1;
            GpsMap.Pack(source, first, 1, (current, total) =>
            {
                Check(current > done && current <= total && total == data.Length + 9);
                done = current;
            });
            Check(done == data.Length + 9);
            GpsMap.Verify(first);

            // Validate the byte layout independently of the bundled reader.
            byte[] a = File.ReadAllBytes(first), b = File.ReadAllBytes(second), c = File.ReadAllBytes(first + ".003");
            const int prefix = 48 + 2*80;
            Check(a.Length == MiB && b.Length == MiB && c.Length == 3*prefix + 31 + 9);
            Check(a.AsSpan(0, 4).SequenceEqual("GPM1"u8) && BitConverter.ToInt32(a, 4) == 48 &&
                BitConverter.ToInt32(b, 8) == 1 && BitConverter.ToInt32(c, 12) == 3 &&
                BitConverter.ToInt32(a, 40) == MiB - prefix && BitConverter.ToInt32(c, 44) == c.Length - prefix);
            Check(Names(a).SequenceEqual(["map.bin", "tiles.trk"]));
            Check(BitConverter.ToInt64(a, 48+80+64) == data.Length && BitConverter.ToUInt32(a, 48+80+76) == 0xcbf43926);
            byte[] joined = [..a[prefix..], ..b[prefix..], ..c[prefix..]];
            Check(joined.AsSpan(0, data.Length).SequenceEqual(data) && joined.AsSpan(data.Length).SequenceEqual("123456789"u8));
            byte[] digest = SHA256.HashData([..joined, ..a[48..prefix], ..a[40..44]]);
            Check(a.AsSpan(16, 16).SequenceEqual(digest.AsSpan(0, 16)));
            GpsMap.Pack(source, PathIn("b.gpsmap"), 1);
            Check(a.SequenceEqual(File.ReadAllBytes(PathIn("b.gpsmap"))));

            Reject(() => GpsMap.Pack(source, first, 1));
            Reject(() => GpsMap.Verify(second));
            File.Delete(second);
            Reject(() => GpsMap.Verify(first));
            Save(second, b[..^1]);
            Reject(() => GpsMap.Verify(first));
            foreach (int offset in new[] { 8, 16, 48, prefix + 17 })
            {
                b[offset] ^= 1;
                Save(second, b);
                Reject(() => GpsMap.Verify(first));
                b[offset] ^= 1;
            }
            Save(second, b);
            GpsMap.Verify(first);
            Save("busy.gpsmap.002", [55]);
            Reject(() => GpsMap.Pack(source, PathIn("busy.gpsmap"), 1));
            Check(!File.Exists(PathIn("busy.gpsmap")) && File.ReadAllBytes(PathIn("busy.gpsmap.002")).Single() == 55);
            try
            {
                GpsMap.Pack(source, PathIn("stop.gpsmap"), 1, (n, _) =>
                {
                    if (n > MiB) throw new OperationCanceledException();
                });
                throw new InvalidDataException("Cancellation ignored.");
            }
            catch (OperationCanceledException) { }
            Check(!work.EnumerateFiles("stop.*").Any() && !work.EnumerateDirectories(".gpm-*").Any());

            string small = PathIn("small.gpsmap");
            Reject(() => GpsMap.Pack(source, small, 0));
            Reject(() => GpsMap.Pack(source, small, 2048));
            Save("Карта/map.bin", []);
            Reject(() => GpsMap.Pack(source, small));
            byte[] header = new byte[112];
            "WLD1"u8.CopyTo(header);
            "m5"u8.CopyTo(header.AsSpan(80));
            Save("Карта/map.bin", header);
            Reject(() => GpsMap.Pack(source, small));
            header.AsSpan(80).Clear();
            Save("Карта/map.bin", header);
            GpsMap.Pack(source, small);
            GpsMap.Verify(small);
            Check(BitConverter.ToInt32(File.ReadAllBytes(small), 40) == 1900*MiB - prefix);

            // An exact boundary must not create an empty trailing volume.
            Save("Карта/map.bin", new byte[MiB - prefix - 9]);
            string exact = PathIn("exact.gpsmap");
            GpsMap.Pack(source, exact, 1);
            GpsMap.Verify(exact);
            Check(new FileInfo(exact).Length == MiB && !File.Exists(exact + ".002"));

            string times=PathIn("city.gpsdata");
            Save("clock/map.bin",header);
            Save("clock/roads1.bin",[1]);
            Save("clock/schedule.bin",[2]);
            Reject(()=>GpsMap.Pack(PathIn("clock"),times));
            Save("clock/scheduled.bin",[3]);
            Save("clock/railtime.bin",[4]);
            GpsMap.Pack(PathIn("clock"),times);
            GpsMap.Verify(times);
            Check(Names(File.ReadAllBytes(times)).SequenceEqual(new[]{"map.bin","railtime.bin","schedule.bin","scheduled.bin"}));
            // A rail-only update is valid. A partial surface update is not,
            // even if the package also includes rail services.
            File.Delete(PathIn("clock/schedule.bin"));
            string rail = PathIn("rail.gpsdata");
            Reject(() => GpsMap.Pack(PathIn("clock"), rail));
            File.Delete(PathIn("clock/scheduled.bin"));
            GpsMap.Pack(PathIn("clock"), rail);
            GpsMap.Verify(rail);
            Check(Names(File.ReadAllBytes(rail)).SequenceEqual(["map.bin", "railtime.bin"]));
            File.Copy(small, PathIn("wrong.gpsdata"));
            Reject(() => GpsMap.Verify(PathIn("wrong.gpsdata")));

            string group = PathIn("group"), packed = PathIn("group.gpsmap");
            Save("group/p02/map.bin", header);
            Reject(() => GpsMap.Pack(group, packed));
            foreach (string season in new[] { "", "winter/" })
            foreach (int mode in new[] { 1, 2, 4 })
            for (int mask = 0; mask <= 7; mask++)
                Save($"group/links/{season}{(mask == 0 ? "" : $"opt{mask}/")}borders{mode}.bin", [1]);
            string network=PathIn("network.gpsmap");
            Directory.CreateDirectory(PathIn("network"));
            Directory.Move(PathIn("group/links"),PathIn("network/links"));
            // The licence cannot substitute for a missing profile.
            File.Delete(PathIn("network/links/winter/opt7/borders4.bin"));
            Save("network/links/BORDERS-LICENSE.txt", [1]);
            Reject(() => GpsMap.Pack(PathIn("network"), network));
            File.Delete(PathIn("network/links/BORDERS-LICENSE.txt"));
            Save("network/links/winter/opt7/borders4.bin", [1]);
            GpsMap.Pack(PathIn("network"),network);
            GpsMap.Verify(network);
            Check(Names(File.ReadAllBytes(network)).Count()==48);
            Directory.Move(PathIn("network/links"),PathIn("group/links"));
            for (int i = 1; i <= 64; i++)
            {
                Save($"group/p{i:00}/map.bin", header);
                Save($"group/p{i:00}/winter/roads2.bin", [2]);
                Save($"group/p{i:00}/MAP-LICENSE.txt", [3]);
            }
            Save("group/p64/RAIL-SOURCES.txt", [1]);
            Save("group/p64/SCHEDULE-SOURCES.txt", [1]);
            Save("group/p64/railtime.bin", [1]);
            Save("group/p64/settings.ini", [1]);
            GpsMap.Pack(group, packed, 1);
            GpsMap.Verify(packed);
            var names = Names(File.ReadAllBytes(packed)).ToArray();
            Check(names.Length == 48 + 64*3 + 3 && names.Contains("links/winter/opt7/borders4.bin") &&
                names.Contains("p64/winter/roads2.bin") && !names.Contains("p64/settings.ini"));
            Save("group/p65/map.bin", header);
            Reject(() => GpsMap.Pack(group, PathIn("too-many.gpsmap")));
        }
        finally { work.Delete(true); }
    }
}
