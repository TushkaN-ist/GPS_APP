using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;

namespace GpsTools
{
    // Keep slot order and limits in sync with src/psp/audio/voice.c.
    internal static partial class VoicePack
    {
        private const int Rate = 44100, TurnCount = 12;
        private static readonly (string Name, string Ru, string En)[] Prompts = {
            ("10.wav", "Через десять метров.", "In 10 meters."),
            ("25.wav", "Через двадцать пять метров.", "In 25 meters."),
            ("50.wav", "Через пятьдесят метров.", "In 50 meters."),
            ("75.wav", "Через семьдесят пять метров.", "In 75 meters."),
            ("100.wav", "Через сто метров.", "In 100 meters."),
            ("150.wav", "Через сто пятьдесят метров.", "In 150 meters."),
            ("200.wav", "Через двести метров.", "In 200 meters."),
            ("300.wav", "Через триста метров.", "In 300 meters."),
            ("500.wav", "Через пятьсот метров.", "In 500 meters."),
            ("left.wav", "Поверните налево.", "Turn left."),
            ("right.wav", "Поверните направо.", "Turn right."),
            ("uturn.wav", "Развернитесь.", "Make a U-turn."),
            ("arrive.wav", "Вы прибыли на место назначения.", "You have arrived at your destination."),
            ("reroute.wav", "Рассчитан новый маршрут.", "Route recalculated.")
        };

        private static byte[] ReadClip(string path)
        {
            using var file = File.OpenRead(path);
            using var input = new BinaryReader(file);
            string Tag() => Encoding.ASCII.GetString(input.ReadBytes(4));
            if (Tag() != "RIFF") throw new InvalidDataException($"{path} — нужен WAV RIFF");
            long end = 8L + input.ReadUInt32();
            if (end > file.Length || Tag() != "WAVE")
                throw new InvalidDataException($"{path} — повреждённый WAV");

            int channels = 0, rate = 0;
            while (file.Position + 8 <= end)
            {
                string tag = Tag();
                long size = input.ReadUInt32();
                long next = file.Position + size;
                if (next > end) throw new InvalidDataException($"{path} — неполные данные WAV");
                if (tag == "fmt ")
                {
                    if (size < 16 || input.ReadUInt16() != 1)
                        throw new InvalidDataException($"{path} — нужен несжатый WAV PCM");
                    channels = input.ReadUInt16();
                    rate = input.ReadInt32();
                    input.ReadUInt32(); // byte rate
                    if (channels < 1 || channels > 2 || rate < 16000 || rate > 48000 ||
                        input.ReadUInt16() != channels * 2 || input.ReadUInt16() != 16)
                        throw new InvalidDataException($"{path} — нужен WAV PCM 16 бит, моно или стерео, от 16 до 48 кГц");
                }
                else if (tag == "data")
                {
                    if (channels == 0 || size % (channels * 2) != 0)
                        throw new InvalidDataException($"{path} — неверный формат данных WAV");
                    int frames = (int)(size / (channels * 2));
                    if (frames * 10L < rate || frames > 3 * rate)
                        throw new InvalidDataException($"{path} — длительность записи должна быть от 0,1 до 3 секунд");
                    return Resample(input.ReadBytes((int)size), frames, channels, rate);
                }
                file.Position = next + (size & 1); // RIFF chunks are word-aligned.
            }
            throw new InvalidDataException($"{path} — нет звуковых данных WAV");
        }

        private static byte[] Resample(byte[] data, int frames, int channels, int rate)
        {
            if (channels == 1 && rate == Rate) return data;
            var mono = new short[frames + 1];
            for (int i = 0; i < frames; ++i)
            {
                int offset = i * 2 * channels;
                short left = BitConverter.ToInt16(data, offset);
                mono[i] = channels == 1 ? left :
                    (short)Math.Round((left + BitConverter.ToInt16(data, offset + 2)) / 2.0);
            }
            // Linear interpolation, extending the last frame for any final fraction.
            mono[frames] = mono[frames - 1];
            var result = new short[(int)Math.Round(frames * (double)Rate / rate)];
            for (int i = 0; i < result.Length; ++i)
            {
                long position = (long)i * rate;
                int j = (int)(position / Rate);
                result[i] = (short)Math.Round(mono[j] + (mono[j + 1] - mono[j]) * (position % Rate) / (double)Rate);
            }
            var pcm = new byte[result.Length * 2];
            Buffer.BlockCopy(result, 0, pcm, 0, pcm.Length);
            return pcm;
        }

        private static void WriteWav(string path, byte[] pcm)
        {
            using var output = new BinaryWriter(File.Open(path, FileMode.CreateNew, FileAccess.Write));
            output.Write(Encoding.ASCII.GetBytes("RIFF"));
            output.Write(36 + pcm.Length);
            output.Write(Encoding.ASCII.GetBytes("WAVEfmt "));
            output.Write(16);
            output.Write((ushort)1); // PCM
            output.Write((ushort)1); // mono
            output.Write(Rate);
            output.Write(Rate * 2);
            output.Write((ushort)2);
            output.Write((ushort)16);
            output.Write(Encoding.ASCII.GetBytes("data"));
            output.Write(pcm.Length);
            output.Write(pcm);
        }

        // Header lengths count mono samples, while data buffers hold bytes.
        private static int Validate(int[] counts)
        {
            int limit = counts.Length == TurnCount ? 25 : 31;
            for (int i = 0; i < counts.Length; ++i)
                if (counts[i] < Rate / 10 || counts[i] > Rate * 3)
                    throw new InvalidDataException($"{Prompts[i].Name} — длительность записи должна быть от 0,1 до 3 секунд");
            int total = counts.Sum();
            if (total > Rate * limit)
                throw new InvalidDataException($"Превышен лимит длительности набора ({limit} с)");
            return total;
        }

        private static byte[][] Load(string path)
        {
            using var input = new BinaryReader(File.OpenRead(path));
            string magic = Encoding.ASCII.GetString(input.ReadBytes(4));
            if (magic != "VPS1" && magic != "VPS2") throw new InvalidDataException("Неизвестный формат набора");
            var counts = new int[magic == "VPS1" ? TurnCount : Prompts.Length];
            for (int i = 0; i < counts.Length; ++i) counts[i] = input.ReadInt32();
            int samples = Validate(counts);
            if (input.BaseStream.Length - input.BaseStream.Position != samples * 2)
                throw new InvalidDataException("Неверная длина файла набора");
            return counts.Select(n => input.ReadBytes(n * 2)).ToArray();
        }

        private static void Save(string path, byte[][] clips)
        {
            var counts = clips.Select(clip => clip.Length / 2).ToArray();
            Validate(counts);
            string temp = Path.Combine(Path.GetDirectoryName(Path.GetFullPath(path)), Path.GetRandomFileName());
            using (var stream = File.Open(temp, FileMode.CreateNew, FileAccess.Write))
            {
                try
                {
                    using (var output = new BinaryWriter(stream))
                    {
                        output.Write(Encoding.ASCII.GetBytes(clips.Length == TurnCount ? "VPS1" : "VPS2"));
                        foreach (int count in counts) output.Write(count);
                        foreach (byte[] clip in clips) output.Write(clip);
                    }
                    if (File.Exists(path)) File.Replace(temp, path, null);
                    else File.Move(temp, path);
                }
                finally { File.Delete(temp); }
            }
        }

        private static bool SamePath(string a, string b) =>
            string.Equals(Path.GetFullPath(a), Path.GetFullPath(b), StringComparison.OrdinalIgnoreCase);

        private static void Pack(string folder, string output)
        {
            var paths = Prompts.Select(p => Path.Combine(folder, p.Name)).ToArray();
            if (paths.Any(p => SamePath(p, output)))
                throw new ArgumentException("Выберите выходной файл вне списка исходных записей");
            bool events = File.Exists(paths[TurnCount]);
            if (events != File.Exists(paths[TurnCount + 1]))
                throw new InvalidDataException("Для VPS2 нужны обе записи arrive.wav и reroute.wav");
            Save(output, paths.Take(events ? Prompts.Length : TurnCount).Select(ReadClip).ToArray());
        }

        private static void Unpack(string path, string folder)
        {
            byte[][] clips = Load(path);
            var paths = Prompts.Take(clips.Length).Select(p => Path.Combine(folder, p.Name)).ToArray();
            if (paths.Any(p => File.Exists(p) || Directory.Exists(p)))
                throw new IOException("В папке уже есть записи с такими именами. Выберите другую папку");
            Directory.CreateDirectory(folder);
            for (int i = 0; i < clips.Length; ++i) WriteWav(paths[i], clips[i]);
        }

        private const string Usage = @"VoicePack.exe DIR OUTPUT
VoicePack.exe --unpack INPUT DIR
VoicePack.exe --list [--language ru|en]
VoicePack.exe --import ARCHIVE OUTPUT [--marble-base FILE] [--ffmpeg EXE]

WAV PCM 16 бит, моно или стерео, 16–48 кГц. От 0,1 до 3 секунд на запись.
VPS2 содержит 14 записей общей длительностью до 31 с. Без arrive.wav и
reroute.wav собирается VPS1 из 12 записей общей длительностью до 25 с.
В конце каждой фразы с расстоянием оставьте короткую естественную паузу.
Для импорта из ZIP OsmAnd или KDE Marble нужен FFmpeg.";

        private static void Run(string[] args)
        {
            string mode = null, language = "ru", marble = null, ffmpeg = null;
            var paths = new List<string>();
            for (int i = 0; i < args.Length; ++i)
            {
                string arg = args[i];
                if (arg == "--help" || arg == "-h") { Console.WriteLine(Usage); return; }
                if (arg == "--") { paths.AddRange(args.Skip(i + 1)); break; }
                if (!arg.StartsWith("-", StringComparison.Ordinal)) { paths.Add(arg); continue; }
                if (arg == "--list" || arg == "--unpack" || arg == "--import")
                {
                    if (mode != null) throw new ArgumentException("Выберите одну операцию");
                    mode = arg;
                    continue;
                }
                string[] option = arg.Split(new[] { '=' }, 2);
                string value = option.Length == 2 ? option[1] : ++i < args.Length ? args[i] : null;
                if (string.IsNullOrEmpty(value)) throw new ArgumentException($"Проверьте параметр {arg}");
                switch (option[0])
                {
                    case "--language": language = value; break;
                    case "--marble-base": marble = value; break;
                    case "--ffmpeg": ffmpeg = value; break;
                    default: throw new ArgumentException($"Неизвестный параметр {arg}");
                }
            }
            if (paths.Count != (mode == "--list" ? 0 : 2) || (language != "ru" && language != "en") ||
                (mode != "--import" && (marble != null || ffmpeg != null)))
                throw new ArgumentException("Проверьте параметры команды");
            switch (mode)
            {
                case "--list":
                    foreach (var p in Prompts) Console.WriteLine("{0,-12} {1}", p.Name, language == "en" ? p.En : p.Ru);
                    break;
                case "--unpack": Unpack(paths[0], paths[1]); break;
                case "--import": Import(paths[0], paths[1], marble, ffmpeg); break;
                default: Pack(paths[0], paths[1]); break;
            }
        }

        private static int Main(string[] args)
        {
            Console.OutputEncoding = new UTF8Encoding(false);
            try { Run(args); return 0; }
            catch (Exception ex)
            {
                Console.Error.WriteLine("VoicePack: " + ex.Message);
                if (ex is ArgumentException) Console.Error.WriteLine(Usage);
                return 2;
            }
        }
    }
}
