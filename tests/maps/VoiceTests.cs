using System.Buffers.Binary;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text;

namespace Maps;

// Exercise the same standalone executable that is shipped in the ZIP files.
internal static class VoiceTests
{
    const int Rate = 44100;
    static readonly string[] Names =
    [
        "10.wav", "25.wav", "50.wav", "75.wav", "100.wav", "150.wav", "200.wav", "300.wav",
        "500.wav", "left.wav", "right.wav", "uturn.wav", "arrive.wav", "reroute.wav"
    ];

    static void Check(bool ok, string detail)
    {
        if (!ok) throw new InvalidDataException("VoicePack test failed: " + detail);
    }

    static string Voice(int expected, params string[] args)
    {
        var start = new ProcessStartInfo(Path.GetFullPath("build/tools/VoicePack.exe"))
        {
            UseShellExecute = false, CreateNoWindow = true,
            RedirectStandardOutput = true, RedirectStandardError = true,
            StandardOutputEncoding = Encoding.UTF8, StandardErrorEncoding = Encoding.UTF8
        };
        foreach (string arg in args) start.ArgumentList.Add(arg);
        using var child = Process.Start(start);
        var stdout = child.StandardOutput.ReadToEndAsync();
        var stderr = child.StandardError.ReadToEndAsync();
        if (!child.WaitForExit(15000))
        {
            child.Kill(true);
            child.WaitForExit();
            throw new TimeoutException("VoicePack.exe timed out.");
        }
        Check(child.ExitCode == expected, $"exit {child.ExitCode} for {string.Join(' ', args)}. {stderr.Result}");
        return expected == 0 ? stdout.Result : stderr.Result;
    }

    // Write small PCM fixtures independently of VoicePack's own WAV writer.
    static void Clip(string path, int frames, int rate = Rate, int channels = 1, int width = 2,
                     params short[] pattern)
    {
        using var wav = new BinaryWriter(File.Create(path));
        int stride = channels * width, size = frames * stride;
        wav.Write("RIFF"u8);
        wav.Write(36 + size);
        wav.Write("WAVEfmt "u8);
        wav.Write(16);
        wav.Write((short)1);
        wav.Write((short)channels);
        wav.Write(rate);
        wav.Write(rate * stride);
        wav.Write((short)stride);
        wav.Write((short)(width * 8));
        wav.Write("data"u8);
        wav.Write(size);
        var data = new byte[size];
        if (width == 1) Array.Fill(data, (byte)128);
        else if (pattern.Length > 0)
        {
            var samples = MemoryMarshal.Cast<byte, short>(data);
            for (int i = 0; i < samples.Length; i++) samples[i] = pattern[i % pattern.Length];
        }
        wav.Write(data);
    }

    static void Populate(string folder, int count = 12, int frames = 4410)
    {
        for (int i = 0; i < count; i++)
            Clip(Path.Combine(folder, Names[i]), frames + i, pattern: [(short)(i - 1000)]);
    }

    static void Prompts(string folder)
    {
        foreach (var (language, text) in new[] { ("ru", "Поверните налево."), ("en", "Turn left.") })
        {
            string listing = Voice(0, "--list", "--language", language);
            var lines = listing.Split('\n', StringSplitOptions.RemoveEmptyEntries);
            Check(lines.Select(line => line.Split(' ')[0]).SequenceEqual(Names), "prompt order");
            Check(listing.Contains(text), "prompt language " + language);
        }
    }

    static void ShippedPacks(string folder)
    {
        foreach (string name in new[] { "voice_public.bin", "voice_en.bin" })
        {
            string source = Path.Combine("assets", name);
            string clips = Path.Combine(folder, "Записи " + name), output = Path.Combine(folder, name);
            Voice(0, "--unpack", source, clips);
            Voice(0, clips, output);
            Check(File.ReadAllBytes(output).SequenceEqual(File.ReadAllBytes(source)), "round trip " + name);
        }
    }

    static void ProtectInput(string folder)
    {
        Populate(folder);
        string first = Path.Combine(folder, Names[0]);
        var old = File.ReadAllBytes(first);
        Voice(2, folder, first);
        Check(File.ReadAllBytes(first).SequenceEqual(old), "overwrote a source recording");
    }

    static void Layout(string folder, int count, string magic, int offset)
    {
        Populate(folder, count);
        string output = Path.Combine(folder, "voice.bin"), clips = Path.Combine(folder, "unpacked");
        Voice(0, folder, output);
        var data = File.ReadAllBytes(output);
        Check(Encoding.ASCII.GetString(data, 0, 4) == magic, magic + " signature");
        for (int i = 0; i < count; i++)
        {
            Check(BitConverter.ToInt32(data, 4 + 4*i) == 4410+i, "sample count " + Names[i]);
            Check(BitConverter.ToInt16(data, offset) == i-1000, "PCM data " + Names[i]);
            offset += 2 * (4410+i);
        }
        Check(data.Length == offset, magic + " length");
        Voice(0, "--unpack", output, clips);
        Check(Directory.GetFileSystemEntries(clips).Length == count, "extracted file count");
        foreach (string name in Names.Take(count))
            Check(File.ReadAllBytes(Path.Combine(clips, name)).SequenceEqual(File.ReadAllBytes(Path.Combine(folder, name))),
                  "extracted WAV " + name);
        Voice(0, clips, output);
        Check(File.ReadAllBytes(output).SequenceEqual(data), "repacked " + magic);
        string sentinel = Path.Combine(clips, "uturn.wav");
        File.WriteAllText(sentinel, "custom");
        Voice(2, "--unpack", output, clips);
        Check(File.ReadAllText(sentinel) == "custom", "unpack overwrote an existing recording");
    }

    static void EventPair(string folder)
    {
        Populate(folder);
        string output = Path.Combine(folder, "voice.bin");
        File.WriteAllText(output, "previous");
        foreach (string name in Names.Skip(12))
        {
            string path = Path.Combine(folder, name);
            Clip(path, 4410);
            string error = Voice(2, folder, output);
            Check(error.Contains("arrive.wav") && error.Contains("reroute.wav"), "missing event pair diagnostic");
            Check(File.ReadAllText(output) == "previous", "incomplete event pair replaced output");
            File.Delete(path);
        }
    }

    static void DurationLimit(string folder)
    {
        const int frames = 25 * Rate / 12;
        string output = Path.Combine(folder, "voice.bin");
        for (int i = 0; i < Names.Length; i++)
            Clip(Path.Combine(folder, Names[i]), i < 12 ? frames : 3 * Rate);
        Voice(0, folder, output);
        var data = File.ReadAllBytes(output);
        Check(data.Length == 60 + 31 * Rate * 2, "31-second pack length");
        Voice(0, "--unpack", output, Path.Combine(folder, "extracted"));
        Clip(Path.Combine(folder, Names[0]), frames + 1);
        Voice(2, folder, output);
        Check(File.ReadAllBytes(output).SequenceEqual(data), "long pack replaced output");
        Array.Resize(ref data, data.Length + 2);
        BinaryPrimitives.WriteInt32LittleEndian(data.AsSpan(4), frames + 1);
        File.WriteAllBytes(output, data);
        Voice(2, "--unpack", output, Path.Combine(folder, "invalid"));
    }

    static void ResampleAndMix(string folder)
    {
        Populate(folder);
        string first = Path.Combine(folder, Names[0]), output = Path.Combine(folder, "voice.bin");
        short[] Samples()
        {
            Voice(0, folder, output);
            var data = File.ReadAllBytes(output);
            return MemoryMarshal.Cast<byte,short>(data.AsSpan(52, 2 * BitConverter.ToInt32(data, 4))).ToArray();
        }
        Clip(first, 4410, 22050, 2, 2, -1000, -3000, 4000, 2000);
        short[] mixed = Samples();
        Check(mixed.Length == 8820 && mixed[..4].SequenceEqual(new short[] { -2000, 500, 3000, 500 })
            && mixed[^2] == 3000 && mixed[^1] == 3000, "stereo mix and interpolation");
        foreach (int rate in new[] { 16000, 48000 })
        {
            Clip(first, rate / 10, rate, pattern: [short.MinValue]);
            var samples = Samples();
            Check(samples.Length == 4410 && samples.All(x => x == short.MinValue), $"resampling {rate} Hz");
        }
    }

    static void BadWav(string folder)
    {
        Populate(folder);
        string first = Path.Combine(folder, Names[0]), output = Path.Combine(folder, "voice.bin");
        File.WriteAllText(output, "previous");
        foreach (var (frames, rate, channels, width) in new[]
                 { (4409, Rate, 1, 2), (132301, Rate, 1, 2), (4410, 8000, 1, 2), (4410, Rate, 1, 1), (4410, Rate, 3, 2) })
        {
            Clip(first, frames, rate, channels, width);
            Voice(2, folder, output);
        }
        Clip(first, 4410);
        File.WriteAllBytes(first, File.ReadAllBytes(first)[..^2]);
        Voice(2, folder, output);
        File.Delete(first);
        Voice(2, folder, output);
        Populate(folder, frames: 25 * Rate / 12);
        Voice(2, folder, output);
        Check(File.ReadAllText(output) == "previous", "invalid WAV or excessive VPS1 duration replaced output");
    }

    static void BadPack(string folder)
    {
        Populate(folder);
        string output = Path.Combine(folder, "voice.bin"), clips = Path.Combine(folder, "extracted");
        Voice(0, folder, output);
        var data = File.ReadAllBytes(output);
        byte[] badMagic = [.. "GPS1"u8, .. data.AsSpan(4)];
        byte[] badSizes = [.. data];
        BinaryPrimitives.WriteInt32LittleEndian(badSizes.AsSpan(4), 0);
        BinaryPrimitives.WriteInt32LittleEndian(badSizes.AsSpan(8), 8821);
        byte[] trailing = [.. data, 0];
        foreach (var bad in new[] { data[..20], badMagic, data[..^2], trailing, badSizes })
        {
            File.WriteAllBytes(output, bad);
            Voice(2, "--unpack", output, clips);
            Check(!Directory.Exists(clips), "created output directory for a corrupt pack");
        }
    }

    public static void Run()
    {
        Action<string>[] tests =
        [
            Prompts, ShippedPacks, ProtectInput, path => Layout(path, 12, "VPS1", 52),
            path => Layout(path, 14, "VPS2", 60), EventPair, DurationLimit, ResampleAndMix, BadWav, BadPack
        ];
        foreach (var test in tests)
        {
            var temp = Directory.CreateTempSubdirectory("GPS Voice ");
            try { test(temp.FullName); }
            finally { temp.Delete(true); }
        }
        Console.WriteLine($"{tests.Length} VoicePack tests passed.");
    }
}
