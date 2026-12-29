using System.Globalization;
using System.Text;

namespace Maps;

internal static class Program
{
    private static int Main(string[] args)
    {
        CultureInfo.CurrentCulture = CultureInfo.InvariantCulture;
        CultureInfo.DefaultThreadCurrentCulture = CultureInfo.InvariantCulture;
        Console.OutputEncoding = new UTF8Encoding(false);
        try
        {
            if (args.Length == 0 || args[0] is "--help" or "-h")
            {
                Console.WriteLine("map_export.exe --config FILE.json\n" +
                    "map_export.exe pack MAP_DIR OUTPUT.gpsmap [--volume-mib 1900]\n" +
                    "map_export.exe pack SCHEDULE_DIR OUTPUT.gpsdata\n" +
                    "map_export.exe verify FIRST.gpsmap|FIRST.gpsdata\n" +
                    "map_export.exe update_ways BASE.osm.pbf PATCH.osc OUTPUT.osm.pbf\n" +
                    "map_export.exe split INPUT.osm.pbf OUTPUT_FOLDER [--plan] [--max-km 1560]\n" +
                    "    [--overlap-km 20] [--box WEST SOUTH EAST NORTH]...\n" +
                    "map_export.exe border_nodes scan|join|pick MANIFEST INPUT OUTPUT\n" +
                    "map_export.exe season_scan MANIFEST.tsv MASKS.tsv [--rebuild NETWORK1,NETWORK2,...]\n" +
                    "map_export.exe transit MAP.bin OUTPUT.bin INPUT.osm.pbf ...\n" +
                    "map_export.exe transit --atlas MANIFEST.tsv GAME STAGE\n" +
                    "map_export.exe parking MAP.bin OUTPUT.bin INPUT.osm.pbf ...\n" +
                    "map_export.exe parking --atlas MANIFEST.tsv GAME STAGE\n" +
                    "map_export.exe region_tiles --tracks FILE --center LAT LON INPUT.osm.pbf ...\n" +
                    "map_export.exe region_graph [--no-winter | --winter] [--wide] [--max-segment N]\n" +
                    "    [--center LAT LON] [--out DIR] INPUT.osm.pbf ...\n" +
                    "map_export.exe border_graph GAME CANDIDATES.tsv OUTPUT_DIR [--winter] [--ferries MANIFEST LINES.tsv] [--mode 1|2|4] [--options 1..7] [--reuse-from LINKS]\n" +
                    "             or --batch JOBS All|Summer|Winter MODES OPTIONS (0..7, comma separated)\n" +
                    "Map tools: extract, tiles, addresses, road_tags, region_graph, region_tiles, region_addresses,\n" +
                    "region_header, link_header, highway_data, highway_boundaries, highway_addresses,\n" +
                    "street_names, vector_data");
                return 0;
            }
            var options = args[1..];
            switch (args[0])
            {
                case "--config" when options.Length == 1: Export.Run(Path.GetFullPath(options[0])); break;
                case "--worker" when options.Length == 0: Export.Compile(); break;
                case "pack" when options.Length == 2 ||
                                 (options.Length == 4 && options[2] == "--volume-mib"):
                    GpsMap.Pack(options[0], options[1], options.Length == 2 ? 1900 : int.Parse(options[3]));
                    Console.WriteLine("GPM1 " + Path.GetFullPath(options[1]));
                    break;
                case "verify" when options.Length == 1:
                    GpsMap.Verify(options[0]);
                    Console.WriteLine("GPM1 OK " + Path.GetFullPath(options[0]));
                    break;
                case "border_nodes": BorderNodes.Run(options); break;
                case "season_scan": SeasonScan.Run(options); break;
                case "transit": Transit.Run(options); break;
                case "parking": Parking.Run(options); break;
                case "border_graph": BorderGraph.Run(options); break;
                case "update_ways": UpdateWays.Run(options); break;
                case "split": Split.Run(options); break;
                case "extract": CityExtract.Run(options); break;
                case "tiles": Tiles.Run(options); break;
                case "addresses": Addresses.Run(options); break;
                case "road_tags": RoadTags.Run(options); break;
                case "region_graph": Graph.Run(options); break;
                case "region_tiles": RegionTiles.Run(options); break;
                case "region_addresses": RegionAddresses.Run(options); break;
                case "region_header": case "link_header": case "highway_data": Descriptors.Run(args[0], options); break;
                case "highway_boundaries": HighwayBoundaries.Run(options); break;
                case "highway_addresses": HighwayAddresses.Run(options); break;
                case "street_names": StreetNames.Run(options); break;
                case "vector_data": VectorData.Run(options); break;
                default: throw new ArgumentException("Проверьте параметры команды. Справка: map_export.exe --help");
            }
            return 0;
        }
        catch (OperationCanceledException)
        {
            Console.WriteLine("CANCELLED Экспорт отменён");
            return 2;
        }
        catch (Exception ex)
        {
            Console.WriteLine("ERROR " + ex.Message.ReplaceLineEndings(" "));
            return 1;
        }
    }
}
