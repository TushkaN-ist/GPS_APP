using System.Text;

namespace Maps;

internal sealed class MapCapacityException(string message) : IOException(message);

internal sealed partial record Export
{
    private const int PartLimit = 64;
    private readonly record struct Piece(string Path, string Original, int Depth = 0);

    private static double SpanKm(double w, double e, double s, double n) =>
        e - w > 180 || w > e ? double.PositiveInfinity :
        Math.Max((e - w) * new Projection((s+n)/2, 0).Scale / 1000, (n-s)*111.32);

    // Keep room for -pNN in the 32-byte area id in each BDR directory.
    private string GroupId()
    {
        string stem = Slug();
        stem = stem[..Math.Min(21, stem.Length)].TrimEnd('-');
        for (int i = 1; i <= 9999; i++)
        {
            string key = i == 1 ? stem : $"{stem}-{i}";
            string root=Path.Combine(Game,"maps",key);
            if (!Path.Exists(Path.Combine(Game, "links", key)) && !Path.Exists(root) && !Path.Exists(root+".gpsmap") &&
                (!Directory.Exists(Path.GetDirectoryName(root)) ||
                    !Directory.EnumerateFiles(Path.GetDirectoryName(root),key+".gpsmap.*").Any()) &&
                !Enumerable.Range(1, PartLimit).Any(n => Path.Exists(Path.Combine(Game, "maps", $"{key}-p{n:00}"))))
                return key;
        }
        throw new IOException("Слишком много карт с одинаковым названием.");
    }

    private string PartName(int number)
    {
        string suffix = $" {number:00}";
        var title = new StringBuilder();
        int bytes = Encoding.UTF8.GetByteCount(suffix);
        foreach (var rune in Name.EnumerateRunes())
        {
            bytes += rune.Utf8SequenceLength;
            if (bytes > 95) break;
            title.Append(rune);
        }
        return title.ToString().TrimEnd() + suffix;
    }

    private void CompileGroup(string[] files, double[] spans, bool capacity)
    {
        if (Center != null || Demo != null)
            throw new InvalidDataException("Для разделения карты включите автоматический выбор центра и демомаршрута.");
        string work = Environment.CurrentDirectory;
        string root = Path.Combine(work, "group");
        string key = GroupId();
        var queue = new List<Piece>();
        var ready = new List<(string Id, string Pbf)>();
        int divisions = 0;
        void Divide(Piece input, double limit, bool requireMultiple)
        {
            if (input.Depth >= 6 || limit <= .05)
                throw new InvalidDataException("Не удалось уменьшить часть карты до лимитов PSP. Выберите меньшую область.");
            string folder = Path.Combine(work, $"cut-{++divisions}");
            var cuts = Split.ForExport(input.Path, folder, limit, requireMultiple);
            if (requireMultiple && cuts.Length < 2)
                throw new InvalidDataException("Не удалось уменьшить часть карты до лимитов PSP. Выберите меньшую область.");
            queue.AddRange(cuts.Select(path => new Piece(path, input.Original, input.Depth+1)));
        }

        // Separate input files are already OSM extracts. Keep them intact when
        // possible, then link them by real shared OSM nodes just like split parts.
        for (int i = 0; i < files.Length; i++)
        {
            if (queue.Count + files.Length - i > PartLimit)
                throw new InvalidDataException("Требуется больше 64 частей. Выберите меньше регионов.");
            Report(3 + 6*i/files.Length, $"Разделение карты · {i+1}/{files.Length}");
            var part = new Piece(Path.GetFullPath(files[i]), Path.GetFileName(Inputs[i]));
            if (capacity && files.Length == 1) Divide(part, spans[i]*.55, true);
            else if (spans[i] > MaxPartKm) Divide(part, Math.Min(1560, MaxPartKm), false);
            else queue.Add(part);
        }

        Directory.CreateDirectory(Path.Combine(root, "maps"));
        while (queue.Count > 0)
        {
            int number = ready.Count+1, count = ready.Count+queue.Count;
            if (count > PartLimit) throw new InvalidDataException("Требуется больше 64 частей. Выберите меньше регионов.");
            var part = queue[0];
            queue.RemoveAt(0);
            string id = $"{key}-p{number:00}";
            string directory = Path.Combine(work, "compile-part");
            Directory.CreateDirectory(Path.Combine(directory, "result"));
            var job = this with { Inputs = [part.Path], Name = PartName(number), MaxPartKm = (2 * Graph.WideHalf - 4) / 1000d };
            partProgress = (value, text) =>
                Report(9 + ((number-1)*74 + 74*value/95)/count, $"Часть {number}/{count} · {text}");
            // The worker is an isolated process. Native tools use fixed names
            // relative to their working directory. Never share them between parts.
            try
            {
                Environment.CurrentDirectory = directory;
                var grid = job.Prepare(out var inputs, out var dimensions);
                if (!grid.HasValue) throw new InvalidDataException("Часть карты выходит за пределы проекции.");
                try { job.CompileMap(inputs, grid.Value); }
                catch (MapCapacityException ex)
                {
                    Console.WriteLine(ex.Message);
                    Divide(part, dimensions[0]*.55, true);
                    continue;
                }
                File.AppendAllText("result/MAP-LICENSE.txt", part.Original + Environment.NewLine);
                Directory.Move("result", Path.Combine(root, "maps", id));
                ready.Add((id,part.Path));
            }
            finally
            {
                Environment.CurrentDirectory = work;
                partProgress = null;
                Clean(directory);
            }
        }
        int modes = ready.Count < 2 ? 0 : ExportBorders.Build(root, ready,
            (percent, text) => Report(83 + percent*11/100, text));
        if (Container)
        {
            // Keep the BDR area IDs stable while shortening internal paths.
            foreach (var part in ready)
                Directory.Move(Path.Combine(root,"maps",part.Id),Path.Combine(root,part.Id[^3..]));
            Directory.Delete(Path.Combine(root,"maps"));
            PackResult(ready.Count==1 ? Path.Combine(root,"p01") : root,key);
        }
        Console.WriteLine($"PARTS {ready.Count} {modes}");
    }

    private string InstallGroup(string source, string marker)
    {
        var ids = Directory.GetDirectories(Path.Combine(source, "maps"))
            .Select(Path.GetFileName).Order(StringComparer.Ordinal).ToArray();
        string key = ids[0][..^4];
        bool fresh = !Directory.Exists(Game);
        string parent = fresh ? Path.GetDirectoryName(Game) : Game;
        Directory.CreateDirectory(parent);
        string stage = Path.Combine(parent, ".gps-" + Guid.NewGuid().ToString("N"));
        var files = new DirectoryInfo(source).GetFiles("*", SearchOption.AllDirectories);
        long total = files.Sum(f => f.Length);
        Progress(95, $"Установка карты · {total/1048576d:F2} МиБ");
        string drive = Path.GetPathRoot(parent);
        if (drive?.Length == 3 && new DriveInfo(drive).AvailableFreeSpace < total)
            throw new IOException("Недостаточно места в папке установки.");

        Directory.CreateDirectory(stage);
        var moved = new Stack<(string From,string To)>();
        bool complete = false;
        try
        {
            if (fresh) CopyTemplate(stage);
            CopyFiles(files, source, stage, total, marker);
            Progress(99, "Завершение установки");
            Check(marker);
            if (fresh) MoveNew(stage, Game, marker);
            else
            {
                void Publish(string relative, string to)
                {
                    string from = Path.Combine(stage, relative);
                    MoveNew(from, to, marker);
                    moved.Push((from, to));
                }
                // The first group can use the original global layout. Existing
                // M5/BDR profiles and previously installed groups stay untouched.
                string links = Path.Combine(Game, "links");
                if (Directory.Exists(Path.Combine(stage,"links")))
                    Publish("links", Directory.Exists(links) ? Path.Combine(links, key) : links);
                Directory.CreateDirectory(Path.Combine(Game, "maps"));
                foreach (string id in ids)
                {
                    Check(marker);
                    Publish(Path.Combine("maps", id), Path.Combine(Game,"maps",id));
                }
            }
            complete = true;
            return Path.Combine(Game,"maps",ids[0]);
        }
        finally
        {
            if (!complete)
                while (moved.TryPop(out var dir)) Directory.Move(dir.To, dir.From);
            if (Directory.Exists(stage)) Clean(stage);
        }
    }
}
