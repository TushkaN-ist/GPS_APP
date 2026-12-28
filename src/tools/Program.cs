using System;
using System.IO;
using System.Text;

namespace GpsTools
{
    internal static class Program
    {
        private static readonly string Usage =
            $"GpsTools.exe lang | art | package [--only {Package.TargetNames}]\n" +
            "GpsTools.exe region --root Russia --maps osm-id[,osm-id] --out FILE.zip\n" +
            "  --root DIR   Project directory (default: two levels above the EXE)\n" +
            "  --out DIR    Output directory (default: assets for lang/art, releases for package,\n" +
            "               releases/v0.21 for package --only public without maps)";

        private static int Main(string[] args)
        {
            Console.OutputEncoding = new UTF8Encoding(false);
            if (args.Length == 0 || args[0] == "--help" || args[0] == "-h")
            {
                Console.WriteLine(Usage);
                return 0;
            }
            try
            {
                string root = Path.GetFullPath(Path.Combine(AppDomain.CurrentDomain.BaseDirectory, "../.."));
                string output = null, only = null, maps = null;
                for (int i = 1; i < args.Length; i += 2)
                {
                    if (i + 1 == args.Length || string.IsNullOrWhiteSpace(args[i + 1]) ||
                        args[i + 1].StartsWith("--", StringComparison.Ordinal))
                        throw new ArgumentException(Usage);
                    string value = args[i + 1];
                    switch (args[i])
                    {
                        case "--root": root = Path.GetFullPath(value); break;
                        case "--out": output = Path.GetFullPath(value); break;
                        case "--maps" when args[0] == "region": maps = value; break;
                        case "--only" when args[0] == "package":
                            if (!Package.IsTarget(value)) throw new ArgumentException(Usage);
                            only = value;
                            break;
                        default: throw new ArgumentException(Usage);
                    }
                }
                string assets = Path.Combine(root, "assets");
                switch (args[0])
                {
                    case "lang":
                        LanguageTemplate.Generate(root, output ?? assets);
                        break;
                    case "art":
                        Art.Generate(assets, output ?? assets);
                        break;
                    case "package":
                        Package.Publish(root, output, only);
                        break;
                    case "region":
                        if (maps == null || output == null || !output.EndsWith(".zip", StringComparison.OrdinalIgnoreCase))
                            throw new ArgumentException(Usage);
                        Package.Region(root, output, maps.Split(','));
                        break;
                    default: throw new ArgumentException(Usage);
                }
                return 0;
            }
            catch (Exception e)
            {
                Console.Error.WriteLine("GpsTools: " + e.Message);
                return 1;
            }
        }
    }
}
