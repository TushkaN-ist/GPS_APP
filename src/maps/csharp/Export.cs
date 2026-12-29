using System.Diagnostics;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace Maps;

// Public protocol used by the WinForms front end. A separate worker owns all
// large arrays, native children and scratch files. Only its supervisor installs.
internal sealed partial record Export(string Name, string[] Inputs, string Game, double[] Center, double[] Demo,
    double MaxPartKm = (2 * Graph.WideHalf - 4) / 1000d, bool Container = true, int VolumeMiB = 1900)
{
    private static readonly string Engine = AppContext.BaseDirectory;
    private static readonly string Template = Path.GetFullPath(Path.Combine(Engine, "../template/GPS_VEC"));
    private static Action<int,string> partProgress;
    private static int lastProgress;
    private static void Report(int value, string text)
    {
        lastProgress = Math.Max(value, lastProgress);
        Console.WriteLine($"PROGRESS {lastProgress} {text}");
    }
    private static void Progress(int value, string text)
    {
        if (partProgress != null) partProgress(value, text);
        else Report(value, text);
    }

    private static Export Parse(string json)
    {
        using var doc = JsonDocument.Parse(json);
        var root = doc.RootElement;
        if (root.ValueKind != JsonValueKind.Object) throw new ArgumentException("Ожидается файл настроек JSON.");
        string name = root.GetProperty("name").GetString()?.Trim().Normalize();
        if (string.IsNullOrEmpty(name) || name.Any(c => char.IsControl(c) || c is '\u2028' or '\u2029') ||
            Encoding.UTF8.GetByteCount(name) > 95)
            throw new ArgumentException("Название должно занимать от 1 до 95 байт в UTF-8 и не содержать управляющих символов.");
        var files = new List<string>();
        foreach (var item in root.GetProperty("inputs").EnumerateArray())
        {
            string file = item.GetString();
            if (string.IsNullOrEmpty(file) || !Path.IsPathFullyQualified(file))
                throw new ArgumentException("Укажите полный путь к каждому файлу PBF.");
            file = Path.GetFullPath(file);
            if (!file.EndsWith(".pbf", StringComparison.OrdinalIgnoreCase) || !File.Exists(file) || new FileInfo(file).Length == 0)
                throw new ArgumentException($"Нужен непустой файл .osm.pbf. Проверьте {file}.");
            if (files.Contains(file, StringComparer.OrdinalIgnoreCase))
                throw new ArgumentException($"Файл выбран дважды. Удалите повтор {Path.GetFileName(file)}.");
            files.Add(file);
        }
        if (files.Count == 0) throw new ArgumentException("Выберите один или несколько файлов .osm.pbf.");
        string game = root.GetProperty("output").GetString();
        if (string.IsNullOrEmpty(game) || !Path.IsPathFullyQualified(game))
            throw new ArgumentException("Укажите полный путь к папке установки.");
        game = Path.TrimEndingDirectorySeparator(Path.GetFullPath(game));
        if (!Path.GetFileName(game).Equals("GPS_VEC", StringComparison.OrdinalIgnoreCase)) game = Path.Combine(game, "GPS_VEC");
        if (game.StartsWith(Path.GetDirectoryName(Template) + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase))
            throw new ArgumentException("Выберите папку вне шаблона экспортёра.");
        if (Path.Exists(game))
        {
            if (!File.Exists(Path.Combine(game, "EBOOT.PBP")))
                throw new ArgumentException("В существующей папке GPS_VEC нет EBOOT.PBP. Выберите другую папку.");
            if (File.Exists(Path.Combine(game, "maps"))) throw new ArgumentException("Путь GPS_VEC/maps занят файлом.");
        }
        else if (!File.Exists(Path.Combine(Template, "EBOOT.PBP")))
            throw new FileNotFoundException("В комплекте экспортёра отсутствует template/GPS_VEC/EBOOT.PBP.");

        double[] Points(string key, int length)
        {
            if (!root.TryGetProperty(key, out var value) || value.ValueKind == JsonValueKind.Null) return null;
            const string error = "Проверьте координаты в градусах. Сначала указывается широта, затем долгота.";
            if (value.ValueKind != JsonValueKind.Array || value.GetArrayLength() != length) throw new ArgumentException(error);
            var result = new double[length];
            for (int i = 0; i < length; i++)
                if (value[i].ValueKind != JsonValueKind.Number || !value[i].TryGetDouble(out result[i]) ||
                    !double.IsFinite(result[i]) || (i % 2 == 0 ? Math.Abs(result[i]) >= 90 : Math.Abs(result[i]) > 180))
                    throw new ArgumentException(error);
            return result;
        }
        var job = new Export(name, files.ToArray(), game, Points("center", 2), Points("demo", 4));
        if (root.TryGetProperty("container", out var container))
            job = job with { Container = container.GetBoolean() };
        if (job.Container && root.TryGetProperty("volumeMiB", out var volume))
        {
            if (volume.ValueKind != JsonValueKind.Number || !volume.TryGetInt32(out int size) || size is < 1 or > 2047)
                throw new ArgumentException("Проверьте размер тома. Допустимо от 1 до 2047 МиБ.");
            job = job with { VolumeMiB = size };
        }
        if (root.TryGetProperty("maxPartKm", out var span))
        {
            double limit = span.GetDouble();
            if (!double.IsFinite(limit) || limit < 1 || limit > job.MaxPartKm)
                throw new ArgumentException("Проверьте размер фрагмента карты.");
            job = job with { MaxPartKm = limit };
        }
        return job;
    }

    private static void Check(string marker)
    {
        if (File.Exists(marker)) throw new OperationCanceledException();
    }

    public static void Run(string path)
    {
        Progress(0, "Проверка исходных файлов и параметров");
        string marker = path + ".cancel";
        Check(marker);
        string json = File.ReadAllText(path);
        var job = Parse(json);
        var work = Directory.CreateTempSubdirectory("gps-vec-");
        try
        {
            File.WriteAllText(Path.Combine(work.FullName, "job.json"), json);
            var start = new ProcessStartInfo(Environment.ProcessPath, "--worker")
            {
                UseShellExecute = false, CreateNoWindow = true, WorkingDirectory = work.FullName,
                RedirectStandardOutput = true, StandardOutputEncoding = Encoding.UTF8
            };
            using var worker = Process.Start(start);
            string error = null;
            worker.OutputDataReceived += (_, e) =>
            {
                if (e.Data == null) return;
                if (e.Data.StartsWith("ERROR ", StringComparison.Ordinal)) error = e.Data[6..];
                else Console.WriteLine(e.Data);
            };
            worker.BeginOutputReadLine();
            try
            {
                while (!worker.WaitForExit(200)) Check(marker);
                worker.WaitForExit(); // drain both the last line and the asynchronous output handler
            }
            finally
            {
                if (!worker.HasExited)
                {
                    worker.Kill(entireProcessTree: true);
                    worker.WaitForExit();
                }
            }
            Check(marker);
            if (worker.ExitCode != 0)
                throw new InvalidDataException(error ?? $"Не удалось обработать карту (код {worker.ExitCode}). Проверьте объём свободной памяти и места для временных файлов.");
            string group = Path.Combine(work.FullName, "group");
            string installed = job.Container ? job.InstallPacked(Path.Combine(work.FullName,"packed"),marker) : Directory.Exists(group)
                ? job.InstallGroup(group, marker)
                : job.Install(Path.Combine(work.FullName, "result"), marker);
            Progress(100, "Карта готова");
            Console.WriteLine("RESULT " + installed);
        }
        finally { Clean(work.FullName); }
    }

    private static void Clean(string dir)
    {
        // On cancellation Windows may briefly hold child process handles open.
        for (int i = 0; i < 10; i++)
        {
            try { Directory.Delete(dir, true); return; }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException)
            {
                if (i == 9) Console.Error.WriteLine($"Не удалось очистить {dir}: {e.Message}");
                else Thread.Sleep(100);
            }
        }
    }

    private string Slug()
    {
        const string letters = "абвгдеёжзийклмнопрстуфхцчшщъыьэюя";
        var latin = "a b v g d e yo zh z i y k l m n o p r s t u f kh ts ch sh sch - y - e yu ya".Split(' ');
        var text = new StringBuilder();
        foreach (char c in Name.ToLowerInvariant())
        {
            int i = letters.IndexOf(c);
            text.Append(i >= 0 ? latin[i] : c.ToString());
        }
        var safe = Regex.Replace(text.ToString(), "[^a-z0-9]+", "-");
        safe = safe[..Math.Min(safe.Length, 24)].Trim('-');
        return "osm-" + (safe.Length == 0 ? "map" : safe);
    }

    private string Install(string result, string marker)
    {
        string slug = Slug(), maps = Path.Combine(Game, "maps");
        string dst = Path.Combine(maps, slug);
        for (int i = 2; Path.Exists(dst) || Path.Exists(dst+".gpsmap"); i++) dst = Path.Combine(maps, $"{slug}-{i}");
        bool fresh = !Directory.Exists(Game);
        string parent = fresh ? Path.GetDirectoryName(Game) : maps;
        Directory.CreateDirectory(parent);
        var files = new DirectoryInfo(result).GetFiles("*", SearchOption.AllDirectories);
        long total = files.Sum(f => f.Length);
        Progress(95, $"Установка карты · {total/1048576d:F2} МиБ");
        var drive = Path.GetPathRoot(parent);
        if (drive?.Length == 3 && new DriveInfo(drive).AvailableFreeSpace < total)
            throw new IOException("Недостаточно места в папке установки.");
        var stage = Path.Combine(parent, ".gps-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(stage);
        bool published = false;
        try
        {
            if (fresh) CopyTemplate(stage);
            string output = fresh ? Path.Combine(stage,"maps",Path.GetFileName(dst)) : stage;
            CopyFiles(files, result, output, total, marker);
            Progress(99, "Завершение установки");
            MoveNew(stage, fresh ? Game : dst, marker);
            published = true;
            return dst;
        }
        finally { if (!published) Clean(stage); }
    }

    private static void CopyTemplate(string stage)
    {
        foreach (string file in Directory.EnumerateFiles(Template, "*", SearchOption.AllDirectories))
        {
            string target = Path.Combine(stage, Path.GetRelativePath(Template, file));
            Directory.CreateDirectory(Path.GetDirectoryName(target));
            File.Copy(file, target);
        }
    }

    private static void CopyFiles(FileInfo[] files, string source, string destination, long total, string marker)
    {
        var buffer = new byte[4 << 20];
        long copied = 0;
        foreach (var file in files)
        {
            string target = Path.Combine(destination, Path.GetRelativePath(source, file.FullName));
            Directory.CreateDirectory(Path.GetDirectoryName(target));
            using var src = file.OpenRead();
            using var to = File.Open(target, FileMode.CreateNew, FileAccess.Write);
            int n;
            while ((n = src.Read(buffer)) != 0)
            {
                Check(marker);
                to.Write(buffer, 0, n);
                copied += n;
            }
        }
        if (copied != total) throw new IOException("Не все данные карты скопированы.");
    }

    private static void MoveNew(string stage, string destination, string marker)
    {
        Check(marker);
        if (Path.Exists(destination)) throw new IOException($"Папка {destination} уже занята. Повторите экспорт.");
        // A scanner can briefly keep a newly copied file open on Windows.
        for (int attempt = 0; ; attempt++)
        {
            try { Directory.Move(stage, destination); return; }
            catch (Exception ex) when (attempt < 8 && ex is IOException or UnauthorizedAccessException
                && Directory.Exists(stage) && !Path.Exists(destination))
            {
                Thread.Sleep(125);
                Check(marker);
            }
        }
    }

    public static void Compile()
    {
        if (!Path.GetFileName(Environment.CurrentDirectory).StartsWith("gps-vec-", StringComparison.Ordinal) ||
            !File.Exists("job.json")) throw new InvalidOperationException("Use --config FILE.json");
        var job = Parse(File.ReadAllText("job.json"));
        Directory.CreateDirectory("result");
        var projection = job.Prepare(out var files, out var spans);
        bool capacity = false;
        if (projection.HasValue)
        {
            try
            {
                job.CompileMap(files, projection.Value);
                if (job.Container) job.PackResult("result",job.GroupId());
                return;
            }
            catch (MapCapacityException ex) { Console.WriteLine(ex.Message); capacity = true; }
        }
        job.CompileGroup(files, spans, capacity);
    }

    private void CompileMap(string[] files, Projection projection)
    {
        var demo = Routes(files, projection);
        if (RegionAddresses.Build(files, projection, Graph.WideHalf, Name, demo, Path.GetFullPath("result/addresses.bin"), Progress))
            Native("export_check", ["--addresses"], "result");
        var sources = files.Select(f => Path.ChangeExtension(f, ".geo")).ToArray();
        RegionTiles.Build(files, sources, "result/tiles.nam", i =>
            Progress(70 + 9*i/files.Length, $"Геометрия дорог, водоёмов и зданий · {i+1}/{files.Length}"), projection);
        Progress(80, "Векторные секторы и обзорные масштабы");
        Directory.CreateDirectory("assets");
        File.Copy(Path.Combine(Engine, "native/assets/font.bin"), "assets/font.bin");
        Native("vector_tiles", ["--center", projection.Lat.ToString("R"), projection.Lon.ToString("R"),
                                "result/tiles.bin", .. sources]);
        Progress(94, "Проверка атласа и размера файлов");
        Native("export_check", ["--map"], "result");
        foreach (var file in new DirectoryInfo("result").GetFiles("*", SearchOption.AllDirectories))
            if (file.Length > int.MaxValue) throw new MapCapacityException("Размер файла карты превышает 2 ГиБ.");
            else if (file.Length <= 0)
                throw new InvalidDataException($"Некорректный размер {file.Name}. Лимит PSP на файл меньше 2 ГиБ.");
    }

    private Projection? Prepare(out string[] files, out double[] spans)
    {
        var notice = new List<string> { Descriptors.Copyright, Descriptors.Source,
            "Map data and derived database licensed under the Open Database License 1.0", Descriptors.License, "", Name };
        files = new string[Inputs.Length];
        spans = new double[Inputs.Length];
        double west = 180, east = -180, south = 90, north = -90;
        for (int i = 0; i < files.Length; i++)
        {
            var name = Path.GetFileName(Inputs[i]);
            Progress(2 + 7*i/files.Length, $"Границы {i+1}/{files.Length} · {name}");
            // All later passes operate on the same local snapshot.
            string file = files[i] = $"input{i}.osm.pbf";
            File.Copy(Inputs[i], file);
            PbfHeader bounds;
            try { bounds = Osm.Header(file); }
            catch (Exception ex) when (ex is InvalidDataException or EndOfStreamException or OverflowException)
            {
                throw new InvalidDataException($"Не удалось прочитать {name}. {ex.Message}", ex);
            }
            notice.Add($"{name} {bounds.Timestamp}".TrimEnd());
            double w = bounds.West, e = bounds.East, s = bounds.South, n = bounds.North;
            if (!bounds.HasBounds)
            {
                w = 180; e = -180; s = 90; n = -90;
                Osm.Read(file, way: road =>
                {
                    if (!road.Tags.ContainsKey("highway")) return;
                    foreach (var p in road.Nodes)
                        if (p.Valid)
                        {
                            w = Math.Min(w, p.Lon); e = Math.Max(e, p.Lon);
                            s = Math.Min(s, p.Lat); n = Math.Max(n, p.Lat);
                        }
                });
                if (w > e) throw new InvalidDataException($"Не удалось прочитать {name}. В файле нет границ или дорог с координатами.");
            }
            spans[i] = SpanKm(w, e, s, n);
            west = Math.Min(west, w); east = Math.Max(east, e);
            south = Math.Min(south, s); north = Math.Max(north, n);
        }
        double lat = Center?[0] ?? (south+north)/2, lon = Center?[1] ?? (west+east)/2;
        var grid = new Projection(lat, lon);
        Console.WriteLine($"Границы {south:F6}, {west:F6} — {north:F6}, {east:F6}");
        Console.WriteLine($"Центр {lat:F6}, {lon:F6}. Охват {(east-west)*grid.Scale/1000:F1} × {(north-south)*111.32:F1} км.");
        if (SpanKm(west, east, south, north) > MaxPartKm) return null;
        if (Math.Abs(lat) >= 90 || east-west > 180 ||
            Math.Max(Math.Max(lon-west, east-lon)*grid.Scale, Math.Max(north-lat, lat-south)*111320) >= Graph.WideHalf - .5)
            throw new InvalidDataException("Карта выходит за пределы 786 км от центра по одной из осей. Используйте автоцентр или меньшие соседние фрагменты без пересечения 180°.");
        File.WriteAllText("result/MAP-LICENSE.txt", string.Join(Environment.NewLine, notice) + Environment.NewLine);
        return grid;
    }

    private int[] Routes(string[] files, Projection grid)
    {
        Progress(10, "Чтение дорог и ограничений движения");
        int changed = Graph.Build(files, ".", grid, Graph.WideHalf, 300,
            () => Progress(20, "Соединение дорог по общим узлам OpenStreetMap"));
        // All modes and both seasons use the same OSM snapshot and grid.
        Progress(21, "Платные участки и покрытие дорог");
        RoadTags.Build(files, grid, "tags.raw");
        Progress(23, "Маршруты общественного транспорта");
        Transit.Build(files, grid, "result/transit.bin");
        Progress(24, "Парковки и подъезды");
        Parking.Build(files, grid, "result/parking.bin");
        var candidates = DemoRoute.Candidates(grid, Demo);
        string[] labels = ["автомобиль", "пешком", "велосипед"];
        var sizes = new uint[6];
        void Compress(int index, int progress, bool winter)
        {
            string mode = (1 << index).ToString();
            string common = $"result/roads{mode}.bin";
            string dest = winter ? $"result/winter/roads{mode}.bin" : common;
            Progress(progress, "Расчёт маршрутов · " + labels[index]);
            Native("region_ch", ["--wide", "raw.bin", mode, "profile.raw"]);
            Progress(progress + 2, "Сжатие дорог · " + labels[index]);
            Native("pack_roads", ["profile.raw", dest]);
            File.Delete("profile.raw");
            if (winter && SameRoadData(common, dest))
            {
                File.Delete(dest);
                return;
            }
            long bytes = new FileInfo(dest).Length;
            if (bytes > int.MaxValue) throw new MapCapacityException("Размер файла карты превышает 2 ГиБ.");
            if (bytes < 32)
                throw new InvalidDataException($"Некорректный размер {dest}. Лимит PSP на файл меньше 2 ГиБ.");
            sizes[index + (winter ? 3 : 0)] = (uint)bytes;
            Progress(progress + 3, "Варианты маршрута · " + labels[index]);
            string options = Path.Combine(Path.GetDirectoryName(dest), $"opt{mode}.bin");
            Native("road_options", [dest, "tags.raw", options, "raw.bin"]);
            ValidateOptions(dest, options, 1 << index);
        }
        for (int i = 0; i < 3; i++) Compress(i, 25 + i * (changed == 0 ? 8 : 4), false);
        File.Delete("raw.bin");
        if (changed != 0)
        {
            Progress(36, "Чтение дорог и ограничений движения");
            Graph.Build(files, ".", grid, Graph.WideHalf, 300,
                () => Progress(38, "Соединение дорог по общим узлам OpenStreetMap"), RoadSeason.Winter);
            Directory.CreateDirectory("result/winter");
            for (int i = 0; i < 3; i++)
                if ((changed & (1 << i)) != 0) Compress(i, 40 + i * 4, true);
            File.Delete("raw.bin");
            if (sizes.Skip(3).Any(size => size != 0))
            {
                using var metadata = new BinaryWriter(File.Create("result/seasons.bin"));
                metadata.Write("SEAS"u8);
                foreach (uint size in sizes) metadata.Write(size);
            }
            else Directory.Delete("result/winter");
        }
        File.Delete("tags.raw");
        Progress(52, "Проверка демонстрационного маршрута на сжатых данных");
        string payload = string.Concat(candidates.Select(c => string.Join(' ', c) + "\n"));
        string result = Native("export_check", [], "result", payload);
        if (result == null) throw new InvalidDataException("Демонстрационный маршрут недоступен. Выберите другие точки на связанных автомобильных дорогах в пределах 200 м или используйте автоподбор.");
        var distances = result.Split(' ', StringSplitOptions.RemoveEmptyEntries).Select(int.Parse).ToArray();
        var coords = candidates[distances[0] - 1];
        Console.WriteLine("Демо, авто / пешком / велосипед — " + string.Join(" / ",
            distances.Skip(1).Select(d => d == 0 ? "недоступно" : $"{d / 10d:F0} м")));
        for (int i = 0; i <= 2; i += 2)
            Console.WriteLine($"  {grid.Lat - coords[i+1]/111320d:F6}, {grid.Lon + coords[i]/grid.Scale:F6}");
        Descriptors.Write("result", grid, Name, coords);
        File.WriteAllText("result/name.txt", Name + Environment.NewLine);
        return coords;
    }

    // The compressed road length alone does not identify a profile. Check
    // the mode, both lengths and the complete OPT1 page index before use.
    internal static void ValidateOptions(string roads, string options, int mode)
    {
        using var r = new BinaryReader(File.OpenRead(roads));
        if (!r.ReadBytes(4).AsSpan().SequenceEqual("MCZ2"u8) || r.ReadInt32() != 1 || r.ReadInt32() != mode)
            throw new InvalidDataException($"Invalid road profile: {roads}");
        r.BaseStream.Position = 20;
        using var check = new RoadOptions(options, mode, r.ReadInt32(), checked((int)r.BaseStream.Length));
    }

    private static bool SameRoadData(string summer, string winter)
    {
        using var a = File.OpenRead(summer);
        using var b = File.OpenRead(winter);
        if (a.Length != b.Length) return false;
        var x = new byte[65536];
        var y = new byte[65536];
        int n;
        while ((n = a.Read(x)) != 0)
        {
            b.ReadExactly(y, 0, n);
            if (!x.AsSpan(0, n).SequenceEqual(y.AsSpan(0, n))) return false;
        }
        return true;
    }

    private static string Native(string program, string[] args, string directory = ".", string payload = null)
    {
        string executable = Path.Combine(Engine, "native", program + ".exe");
        if (!File.Exists(executable) || new FileInfo(executable).Length == 0)
            throw new FileNotFoundException($"В комплекте экспортёра нет исправного файла {program}.exe.");
        var start = new ProcessStartInfo(executable)
        {
            WorkingDirectory = directory, UseShellExecute = false, CreateNoWindow = true,
            RedirectStandardInput = true, StandardInputEncoding = Encoding.ASCII,
            RedirectStandardOutput = true, StandardOutputEncoding = Encoding.UTF8,
            RedirectStandardError = true, StandardErrorEncoding = Encoding.UTF8
        };
        foreach (string arg in args) start.ArgumentList.Add(arg);
        using var proc = Process.Start(start);
        void Log(string line)
        {
            Console.WriteLine(line);
            if (program != "vector_tiles" || !line.StartsWith('z')) return;
            var m = Regex.Match(line, @"^z(\d+) (\d+)/(\d+) ");
            if (m.Success) Progress(93 - int.Parse(m.Groups[1].Value),
                $"Масштаб {m.Groups[1].Value} · {m.Groups[2].Value} из {m.Groups[3].Value} блоков");
        }
        proc.ErrorDataReceived += (_, e) => { if (e.Data != null) Log(e.Data); };
        proc.BeginErrorReadLine();
        if (payload != null) proc.StandardInput.Write(payload);
        proc.StandardInput.Close();
        string result = null;
        while (proc.StandardOutput.ReadLine() is string line)
        {
            if (payload == null) Log(line);
            else if (!string.IsNullOrWhiteSpace(line)) result = line;
        }
        proc.WaitForExit();
        if (proc.ExitCode != 0)
        {
            string reason = program switch
            {
                "export_check" => "Проверка данных на совместимость с PSP не пройдена",
                "vector_tiles" => "Не удалось создать векторную карту",
                "region_ch" => "Не удалось построить граф дорог для выбранного режима",
                "road_options" => "Не удалось подготовить варианты маршрута",
                _ => "Не удалось сжать граф дорог"
            };
            throw new InvalidDataException($"{reason} ({program}, код {proc.ExitCode}).");
        }
        return result;
    }
}
