#nullable enable
using System.Globalization;
using System.Text.RegularExpressions;

// A train's operating date is the date at its origin. Index 0 is the
// previous day so passengers can still board its night run on day 1.
sealed partial class Feed
{
    const uint AllTrainDays = 0x7fffffffu;
    static readonly Regex TrainKey = new(@"^[a-z0-9(),-]+~[a-z0-9(),-]+~\d{4}$",
        RegexOptions.CultureInvariant | RegexOptions.NonBacktracking);
    static readonly Regex DayCell = new(
        """<td class="([^"]*)" data-calendar-date="(\d{4}-\d\d-\d\d)" aria-label="(\d\d\.\d\d\.\d{4}) — (есть отправление|нет отправления)""",
        RegexOptions.CultureInvariant | RegexOptions.NonBacktracking);

    static uint TrainDays(string directory, string key, DateOnly first)
    {
        if (!TrainKey.IsMatch(key)) throw new InvalidDataException("Invalid train key " + key);
        string file = Path.Combine(directory, key + ".html");
        if (!File.Exists(file)) throw new InvalidDataException("Missing train calendar " + key);
        string page = File.ReadAllText(file);
        if (!page.Contains($"rel=\"canonical\" href=\"https://elektrichki.net/dni-sledovania/{key}/\"",
                           StringComparison.Ordinal))
            throw new InvalidDataException("Wrong train calendar " + key);
        uint seen = 0, running = 0;
        var months = new HashSet<(int Year,int Month)>();
        foreach (Match m in DayCell.Matches(page))
        {
            DateOnly date = DateOnly.ParseExact(m.Groups[2].Value, "yyyy-MM-dd", CultureInfo.InvariantCulture);
            months.Add((date.Year, date.Month));
            int i = date.DayNumber - first.DayNumber + 1;
            if (i is < 0 or > 30) continue;
            uint bit = 1u << i;
            bool runs = m.Groups[1].Value.Split(' ').Contains("is-running");
            if ((seen & bit) != 0 || runs != (m.Groups[4].Value == "есть отправление") ||
                date.ToString("dd.MM.yyyy", CultureInfo.InvariantCulture) != m.Groups[3].Value)
                throw new InvalidDataException($"Ambiguous service date {date:yyyy-MM-dd} for {key}");
            seen |= bit;
            if (runs) running |= bit;
        }
        // Some calendars start at the beginning of the current month or
        // end early. Only explicitly published running dates are usable.
        if ((seen & ~1u) == 0) throw new InvalidDataException("No service dates in range for " + key);
        for (int i = 0; i <= 30; i++)
        {
            var day = first.AddDays(i-1);
            if (months.Contains((day.Year,day.Month)) && (seen & (1u << i)) == 0)
                throw new InvalidDataException($"Missing date {day:yyyy-MM-dd} for {key}");
        }
        return running;
    }

    static Dictionary<string, uint> TrainCancellations(string file, DateOnly first)
    {
        var result = new Dictionary<string, uint>(StringComparer.Ordinal);
        if (!File.Exists(file)) return result;
        foreach (var row in File.ReadLines(file).Skip(1))
        {
            var f = row.Split('\t');
            if (f.Length != 4 || !TrainKey.IsMatch(f[0]) || !f[3].StartsWith("https://", StringComparison.Ordinal))
                throw new InvalidDataException("Invalid rail cancellation: " + row);
            var begin = DateOnly.ParseExact(f[1], "yyyy-MM-dd", CultureInfo.InvariantCulture);
            var end = DateOnly.ParseExact(f[2], "yyyy-MM-dd", CultureInfo.InvariantCulture);
            if (end < begin) throw new InvalidDataException("Inverted rail cancellation: " + row);
            uint mask = result.GetValueOrDefault(f[0]);
            for (int i = 0; i <= 30; i++)
            {
                var day = first.AddDays(i-1);
                if (day >= begin && day <= end) mask |= 1u << i;
            }
            if (mask != 0) result[f[0]] = mask;
        }
        return result;
    }

    static void WriteTrainDays(string path, List<Train> trains, DateOnly start)
    {
        using var output = new StreamWriter(path, false, new System.Text.UTF8Encoding(false));
        output.WriteLine("key\tnumber\tdays_hex\torigin_dates");
        foreach (var t in trains)
        {
            var dates = Enumerable.Range(0, 31).Where(i => (t.Days & (1u << i)) != 0)
                .Select(i => start.AddDays(i - 1).ToString("yyyy-MM-dd", CultureInfo.InvariantCulture));
            output.WriteLine($"{t.Key}\t{t.Number & 65535}\t{t.Days:x8}\t{string.Join(',',dates)}");
        }
    }
}
