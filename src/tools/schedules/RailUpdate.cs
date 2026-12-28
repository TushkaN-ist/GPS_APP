#nullable enable
using System.IO.Compression;
using System.Net;
using System.Text.RegularExpressions;

sealed partial class Feed
{
    // One cache directory per Moscow date. A retry reuses only complete pages
    // of that snapshot. Network or format errors never replace a usable ZIP.
    public static async Task RefreshRail(string cache, string network, string stationList, string output)
    {
        string date = DateTime.UtcNow.AddHours(3).ToString("yyyy-MM-dd");
        string source = Path.Combine(cache, "rail-" + date);
        Directory.CreateDirectory(source);
        using var guard = new FileStream(Path.Combine(source, "refresh.lock"), FileMode.OpenOrCreate,
                                          FileAccess.Write, FileShare.None);
        using var client = new HttpClient(new HttpClientHandler { AutomaticDecompression = DecompressionMethods.All })
        {
            Timeout = TimeSpan.FromSeconds(45), MaxResponseContentBufferSize = 12 * 1024 * 1024
        };
        client.DefaultRequestHeaders.UserAgent.ParseAdd("GPS-Vector-Rail-Update/0.21");
        async Task<string> Fetch(string folder, string id, string url, string marker)
        {
            if (!Regex.IsMatch(id, @"^[a-z0-9(),~-]+$")) throw new InvalidDataException("Invalid page ID");
            var directory = Directory.CreateDirectory(Path.Combine(source, folder));
            string path = Path.Combine(directory.FullName, id + ".html");
            bool cached = File.Exists(path);
            string html;
            if (cached) html = File.ReadAllText(path);
            else
            {
                await Task.Delay(750);
                try { html = await client.GetStringAsync(url); }
                catch (HttpRequestException e) { throw new IOException($"{url} — {e.Message}", e); }
            }
            if (!html.Contains(marker, StringComparison.Ordinal))
                throw new InvalidDataException("Нет таблицы в " + url);
            if (!cached)
            {
                File.WriteAllText(path + ".tmp", html);
                File.Move(path + ".tmp", path, true);
            }
            return html;
        }

        Console.WriteLine($"Москва · {date} · Метро и МЦК");
        string? backup = null;
        try
        {
            await Fetch("metro", "stations", "https://mosmetro.ru/passengers/information/stations", "scheduleTrains");
        }
        catch (Exception e) when (e is IOException or TaskCanceledException or InvalidDataException)
        {
            Console.WriteLine("Справочник метро недоступен. " + e.Message);
            backup = Path.Combine(cache, "metro");
        }
        var stations = File.ReadLines(stationList).Skip(1).Select(line => line.Split('\t')[0]).ToArray();
        var dates = new SortedSet<string>(StringComparer.Ordinal);
        for (int i = 0; i < stations.Length; i++)
        {
            if (i % 10 == 0) Console.WriteLine($"Станции · {i + 1}/{stations.Length}");
            string url = $"https://moskva.elektrichki.net/raspisanie/{stations[i]}/";
            var board = await Fetch("boards", stations[i], url, $"rel=\"canonical\" href=\"{url}\"");
            foreach (Match row in BoardEntries(board, stations[i]))
                if (row.Groups[5].Success && row.Groups[2].Value[0] is '6' or '7')
                    dates.Add(row.Groups[5].Value);
        }
        if (dates.Count == 0) throw new InvalidDataException("Календари поездов не найдены.");
        int n = 0;
        foreach (var key in dates)
        {
            if (!TrainKey.IsMatch(key)) throw new InvalidDataException("Invalid train key " + key);
            if (n++ % 10 == 0) Console.WriteLine($"Календари · {n}/{dates.Count}");
            await Fetch("calendars", key, $"https://elektrichki.net/dni-sledovania/{key}/", "data-calendar-date=");
        }
        File.Copy(Path.Combine(cache, "rail-cancellations.tsv"), Path.Combine(source, "rail-cancellations.tsv"), true);
        Console.WriteLine("Проверяю даты, станции и время пересадок…");
        BuildRail(source, network, stationList, date, output, backup);
    }

    static void RailUpdateZip(string output, DateOnly first, string source, string metroStatus)
    {
        string overrides = Path.Combine(source, "rail-cancellations.tsv");
        string links = File.Exists(overrides) ? string.Join("\n", File.ReadLines(overrides).Skip(1)
            .Select(line => line.Split('\t')[3]).Distinct()) : "";
        var note = $"""
            GPS Vector · Москва и Московская область · {first:dd.MM.yyyy} — {first.AddDays(29):dd.MM.yyyy}, МСК
            Срок кэша выбран приложением. Перед поездкой сверяйте время у перевозчика.
            {metroStatus}
            https://mosmetro.ru/passengers/information/stations
            https://mosmetro.ru/passengers/information/schedule
            https://mosmetro.ru/passengers/development/mcc/about
            https://mosmetro.ru/news/details/6606
            Пригородные поезда и МЦД, таблицы станций и календари отдельных рейсов
            https://moskva.elektrichki.net/
            https://elektrichki.net/dni-sledovania/
            Сверка МЦД-3 и дополнительные отмены по сообщениям перевозчика
            https://mtppk.ru/passengers/raspis/
            {links}
            Геометрия станций © участники OpenStreetMap, ODbL 1.0
            https://www.openstreetmap.org/copyright
            Оперативные изменения не отслеживаются. Только для личного использования.
            """;
        File.WriteAllText(Path.Combine(output, "RAIL-SOURCES.txt"), note + "\n");
        string zip = Path.Combine(output, "GPS-PSP-Rail-Dates.zip");
        string tmp = zip + "." + Guid.NewGuid().ToString("N") + ".tmp";
        string[] names = ["railtime.bin", "RAIL-SOURCES.txt"];
        const string prefix = "GPS_VEC/links/m5/";
        try
        {
            using (var z = ZipFile.Open(tmp, ZipArchiveMode.Create))
                foreach (string name in names) z.CreateEntryFromFile(Path.Combine(output, name), prefix + name);
            using (var z = ZipFile.OpenRead(tmp))
                foreach (string name in names)
                {
                    using var stream = z.GetEntry(prefix + name)!.Open();
                    using var check = new MemoryStream();
                    stream.CopyTo(check);
                    if (!check.ToArray().AsSpan().SequenceEqual(File.ReadAllBytes(Path.Combine(output, name))))
                        throw new InvalidDataException("ZIP verification failed for " + name);
                }
            File.Move(tmp, zip, true);
        }
        finally { File.Delete(tmp); }
        Console.WriteLine($"Обновление на {first:dd.MM.yyyy} — {first.AddDays(29):dd.MM.yyyy}\n{Path.GetFullPath(zip)}");
    }
}
