using System;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Threading.Tasks;

namespace GpsTools
{
    internal static partial class VoicePack
    {
        private static string Decoder(string path)
        {
            if (path == null)
            {
                foreach (string dir in (Environment.GetEnvironmentVariable("PATH") ?? "").Split(';'))
                {
                    if (string.IsNullOrWhiteSpace(dir)) continue;
                    string candidate = Path.Combine(dir.Trim('"'), "ffmpeg.exe");
                    if (File.Exists(candidate)) return Path.GetFullPath(candidate);
                }
            }
            else if (File.Exists(path)) return Path.GetFullPath(path);
            throw new FileNotFoundException("Не найден FFmpeg. Добавьте его в PATH или укажите --ffmpeg EXE");
        }

        // Only read the expected audio entries. Never extract paths or run scripts from the ZIP.
        private static byte[] Decode(ZipArchive zip, string name, string ffmpeg)
        {
            var matches = zip.Entries.Where(e => e.Name == name + ".ogg").Take(2).ToArray();
            if (matches.Length != 1 || matches[0].Length <= 0 || matches[0].Length > 1024 * 1024)
                throw new InvalidDataException($"В архиве нужна одна короткая запись {name}.ogg");
            byte[] ogg;
            using (var input = new BinaryReader(matches[0].Open()))
            {
                ogg = input.ReadBytes((int)matches[0].Length + 1);
                if (ogg.Length != matches[0].Length)
                    throw new InvalidDataException($"Неверная длина записи {name}.ogg");
            }
            var start = new ProcessStartInfo(ffmpeg,
                $"-loglevel error -f ogg -t 3.1 -i pipe:0 -t 3.1 -ac 1 -ar {Rate} " +
                "-af volume=0.88,afade=t=in:d=0.004,areverse,afade=t=in:d=0.005,areverse -f s16le pipe:1")
            {
                UseShellExecute = false, CreateNoWindow = true,
                RedirectStandardInput = true, RedirectStandardOutput = true
            };
            using var process = Process.Start(start);
            using var pcm = new MemoryStream();
            // Both pipes can fill up. Pump them independently while enforcing the time limit.
            var read = process.StandardOutput.BaseStream.CopyToAsync(pcm);
            var write = Task.Run(() =>
            {
                using var input = process.StandardInput.BaseStream;
                input.Write(ogg, 0, ogg.Length);
            });
            if (!process.WaitForExit(10000))
            {
                process.Kill();
                throw new TimeoutException($"FFmpeg не успел обработать {name}.ogg за 10 секунд");
            }
            Task.WhenAll(read, write).GetAwaiter().GetResult();
            if (process.ExitCode != 0 || pcm.Length == 0 || (pcm.Length & 1) != 0)
                throw new InvalidDataException($"Не удалось декодировать {name}.ogg");
            return pcm.ToArray();
        }

        private static void Import(string archive, string output, string marbleBase, string ffmpeg)
        {
            if (SamePath(archive, output) || (marbleBase != null && SamePath(marbleBase, output)))
                throw new ArgumentException("Выберите отдельный выходной файл для импорта");
            string decoder = Decoder(ffmpeg);
            using var zip = new ZipArchive(File.OpenRead(archive), ZipArchiveMode.Read);
            byte[] Clip(string name) => Decode(zip, name, decoder);
            var clips = new byte[Prompts.Length][];
            if (marbleBase != null)
            {
                Array.Copy(Load(marbleBase), clips, TurnCount);
                clips[TurnCount] = Clip("Arrive");
                clips[TurnCount + 1] = Clip("RouteCalculated");
            }
            else
            {
                byte[] after = Clip("after"), metres = Clip("metrov");
                for (int i = 0; i < TurnCount; ++i)
                {
                    string key = Path.GetFileNameWithoutExtension(Prompts[i].Name);
                    if (key == "left" || key == "right") clips[i] = Clip(key);
                    else if (key == "uturn") clips[i] = Clip("make_uturn");
                    else clips[i] = after.Concat(Clip(key)).Concat(metres).Concat(new byte[2 * (Rate / 20)]).ToArray();
                }
                clips[TurnCount] = Clip("reached_destination");
                // Leave a pause between the OsmAnd event and the next turn prompt.
                clips[TurnCount + 1] = Clip("route_calculate").Concat(new byte[2 * (Rate / 4)]).ToArray();
            }
            Save(output, clips);
        }
    }
}
