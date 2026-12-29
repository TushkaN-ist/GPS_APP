namespace Maps;

// File selection and package rules are shared by the writer and verifier.
internal static partial class GpsMap
{
    const int MaxParts = 64;
    static readonly HashSet<string> TimetableFiles = new(StringComparer.Ordinal)
    {
        "map.bin", "schedule.bin", "scheduled.bin", "railtime.bin", "SCHEDULE-SOURCES.txt", "RAIL-SOURCES.txt"
    };
    static readonly string[] Seasons = ["", "winter/"];
    static readonly int[] Modes = [1, 2, 4];
    static readonly string[] BorderProfiles = (
        from season in Seasons
        from mode in Modes
        from mask in Enumerable.Range(0, 8)
        let option = mask == 0 ? "" : $"opt{mask}/"
        select $"links/{season}{option}borders{mode}.bin"
    ).ToArray();
    static readonly HashSet<string> Names = AllowedNames();

    static bool IsTimetable(string file) =>
        Path.GetExtension(file).Equals(".gpsdata", StringComparison.OrdinalIgnoreCase);

    // Include only known map assets, even if packing a legacy game folder
    // which also contains settings, favourites, logs or GPS positions.
    static HashSet<string> AllowedNames()
    {
        var names = new HashSet<string>(TimetableFiles, StringComparer.OrdinalIgnoreCase)
        {
            "name.txt", "area.bin", "addresses.bin", "seasons.bin", "transit.bin", "MAP-LICENSE.txt",
            "tiles.bin", "tiles.lbl", "tiles.nam", "tiles.trk", "parking.bin"
        };
        foreach (string season in Seasons)
        foreach (int mode in Modes)
        {
            names.Add($"{season}roads{mode}.bin");
            names.Add($"{season}opt{mode}.bin");
        }
        var region = names.ToArray();
        for (int i = 1; i <= MaxParts; i++)
            foreach (string name in region) names.Add($"p{i:00}/{name}");
        names.UnionWith(BorderProfiles);
        names.Add("links/BORDERS-LICENSE.txt");
        names.Add("links/countries.tsv");
        return names;
    }

    static bool IsLink(string name) => name.StartsWith("links/", StringComparison.Ordinal);

    // Inputs have already been canonicalised, with no duplicate section names.
    static bool HasContent(IReadOnlyCollection<string> names, bool timetable)
    {
        if (timetable)
        {
            bool surface = names.Contains("schedule.bin");
            return names.All(TimetableFiles.Contains) && names.Contains("map.bin") &&
                surface == names.Contains("scheduled.bin") && (surface || names.Contains("railtime.bin"));
        }

        // A standalone network must contain every seasonal / route profile.
        if (names.All(IsLink)) return BorderProfiles.All(names.Contains);

        int parts = names.Where(n => n.StartsWith('p') && n.Length > 3 && n[3] == '/')
                         .Select(n => int.Parse(n.AsSpan(1, 2))).DefaultIfEmpty().Max();
        if (parts == 0) return names.Contains("map.bin") && !names.Any(IsLink);
        return !names.Contains("map.bin") && Enumerable.Range(1, parts).All(i => names.Contains($"p{i:00}/map.bin"));
    }

    static (string Name, FileInfo File)[] Sources(string sourceDir, bool timetable)
    {
        var files = new Dictionary<string, FileInfo>(StringComparer.Ordinal);
        void Scan(DirectoryInfo folder, string prefix)
        {
            foreach (var item in folder.EnumerateFileSystemInfos())
            {
                string path = prefix + item.Name;
                if (item is DirectoryInfo sub)
                {
                    if (timetable) continue;
                    string child = path + "/";
                    if (!Names.Any(n => n.StartsWith(child, StringComparison.OrdinalIgnoreCase)))
                    {
                        // Never silently omit the last part of a larger set.
                        if (prefix == "" && path[0] is 'p' or 'P' && path.Length > 1 && path.Skip(1).All(char.IsAsciiDigit))
                            throw new InvalidDataException($"Проверьте нумерацию частей карты от p01 до p{MaxParts:00}.");
                        continue;
                    }
                    Check(!item.Attributes.HasFlag(FileAttributes.ReparsePoint), path);
                    Scan(sub, child);
                }
                else if (item is FileInfo file && Names.TryGetValue(path, out string name))
                {
                    if (timetable && !TimetableFiles.Contains(name)) continue;
                    Check(!file.Attributes.HasFlag(FileAttributes.ReparsePoint) && files.TryAdd(name, file), path);
                    Check(file.Length is > 0 and <= int.MaxValue, $"Неверный размер файла {name}.");
                }
            }
        }
        Scan(new DirectoryInfo(sourceDir), "");
        Check(files.Count is > 0 and <= MaxFiles && HasContent(files.Keys, timetable),
            timetable ? "Проверьте карту и файлы расписаний." : "Проверьте map.bin и нумерацию частей карты.");
        return files.OrderBy(p => p.Key, StringComparer.Ordinal).Select(p => (p.Key, p.Value)).ToArray();
    }

    // A WLD1 view delegates its roads and tiles to a separate atlas.
    // Packing only that descriptor would produce a broken standalone map.
    static void CheckDescriptor(FileStream input, string name)
    {
        Span<byte> header = stackalloc byte[112];
        int read = (int)Math.Min(input.Length, header.Length);
        input.ReadExactly(header[..read]);
        input.Position = 0;
        if (read >= 4 && header[..4].SequenceEqual("WLD1"u8))
            Check(read == header.Length && !header[80..].ContainsAnyExcept((byte)0), $"Для {name} необходим общий атлас дорог.");
    }
}
