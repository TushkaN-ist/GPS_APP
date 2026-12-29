using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.RegularExpressions;
using static Exporter.Languages;

namespace Exporter
{
    // Embedded in MapExporter.exe. Browsing and searching never require network access.
    internal sealed class MapRegion
    {
        public static readonly string Cache = Path.Combine(
            Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "GPS_VEC", "regions");
        public static readonly MapRegion[] All = Read().ToArray();
        private readonly string ru, en, areaRu, areaEn, keywords;
        public readonly string Id;
        public readonly long Estimate;
        public readonly Uri Source;
        public string Name => Current == "ru" ? ru : en;
        public string Area => Current == "ru" ? areaRu : areaEn;
        public string FileName => Id + ".osm.pbf";
        public string Provider => Source.Host == "download.geofabrik.de" ? "Geofabrik" : "OSM France";
        public override string ToString() => Name;

        // These extracts have been split into multiple maps in the local builds.
        public bool Wide => Id == "kazakhstan" || Id == "chukotka_autonomous_okrug" ||
            Id == "khabarovsk_krai" || Id == "sakha_republic" || Id == "arkhangelsk_oblast" ||
            Id == "krasnoyarsk_krai";

        private MapRegion(string[] row)
        {
            Id = row[0]; ru = row[1]; en = row[2]; areaRu = row[3]; areaEn = row[4];
            Estimate = long.Parse(row[5], System.Globalization.CultureInfo.InvariantCulture);
            Source = new Uri(row[6], UriKind.Absolute);
            keywords = Normalize(string.Join(" ", row.Take(5)) + " " + row[7]);
        }
        private static IEnumerable<MapRegion> Read()
        {
            var ids = new HashSet<string>();
            using (var input = new StreamReader(typeof(MapRegion).Assembly.GetManifestResourceStream("Exporter.regions.tsv"),
                                                new UTF8Encoding(false, true)))
            {
                input.ReadLine();
                string line;
                while ((line = input.ReadLine()) != null)
                {
                    if (line.Length == 0) continue;
                    string[] row = line.Split('\t');
                    if (row.Length != 8 || !Regex.IsMatch(row[0], @"^[a-z0-9_-]+$") || !ids.Add(row[0]))
                        throw new InvalidDataException("Invalid regions.tsv entry: " + row[0]);
                    yield return new MapRegion(row);
                }
            }
        }

        private static string Normalize(string s) => s.ToLowerInvariant().Replace('ё', 'е')
            .Replace('-', ' ').Replace('_', ' ').Replace('–', ' ');
        public static IEnumerable<MapRegion> Search(string query, string area)
        {
            string[] words = Normalize(query).Split((char[])null, StringSplitOptions.RemoveEmptyEntries);
            return All.Where(r => (area == null || area == r.Area) && words.All(w => r.keywords.Contains(w)))
                .OrderBy(r => r.Name, StringComparer.CurrentCultureIgnoreCase);
        }

        public static MapRegion FromCache(string path)
        {
            if (!string.Equals(Path.GetDirectoryName(path), Cache, StringComparison.OrdinalIgnoreCase)) return null;
            string file = Path.GetFileName(path);
            return All.FirstOrDefault(r => r.FileName.Equals(file, StringComparison.OrdinalIgnoreCase));
        }
    }
}
