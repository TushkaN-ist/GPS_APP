using System.Text;
using Pt = (int X,int Y);
using static Maps.Addresses;

namespace Maps;

// Convert city addresses to the shared M5 grid, preserving the ADR1 street
// and house order as well as the GPS1 demonstration route.
internal static class VectorData
{
    static void Copy(string source, string destination, string folder, params string[] files)
    {
        string dest = Path.Combine(destination,folder);
        Directory.CreateDirectory(dest);
        foreach (string file in files)
        {
            string src = Path.Combine(source,folder,file);
            string target = Path.Combine(dest,file);
            if (File.Exists(src)) File.Copy(src,target,true);
            else if (!File.Exists(target))
                throw new FileNotFoundException($"{src} is missing. Run tools/build_highway.ps1 -Stage All first.");
        }
    }

    static void ConvertCity(string source,string index,string destination,Projection grid)
    {
        using var map = new BinaryReader(File.OpenRead(Path.Combine(source,"map.bin")));
        if (!map.ReadBytes(4).AsSpan().SequenceEqual("GPS1"u8))
            throw new InvalidDataException($"Expected a GPS1 pack in {source}");
        map.BaseStream.Position = 16;
        Projection original = ReadProjection(map);
        byte[] name = map.ReadBytes(32);
        string city = Encoding.UTF8.GetString(name).TrimEnd('\0');
        Pt ProjectPoint(int x,int y) => HighwayAddresses.Reproject(original,grid,x,y);
        Pt start = ProjectPoint(map.ReadInt32(),map.ReadInt32());
        Pt finish = ProjectPoint(map.ReadInt32(),map.ReadInt32());

        Console.WriteLine($"Converting city addresses from {index}");
        using var addresses = new BinaryReader(File.OpenRead(index));
        if (!addresses.ReadBytes(4).AsSpan().SequenceEqual("ADR1"u8))
            throw new InvalidDataException($"Expected ADR1 in {index}");
        int count = addresses.ReadInt32(), total = addresses.ReadInt32(), bytes = addresses.ReadInt32();
        if (ReadProjection(addresses) != original) throw new InvalidDataException($"Address projection mismatch in {index}");
        if (count is <= 0 or > 12000 || total is < 0 or > 120000 || bytes is <= 0 or > 1048576)
            throw new InvalidDataException("Invalid ADR1 sizes");
        int houseStart = 40 + (count+1)*12;
        addresses.BaseStream.Position = houseStart + total*8;
        byte[] pool = addresses.ReadBytes(bytes);
        if (pool.Length != bytes || addresses.BaseStream.Position != addresses.BaseStream.Length)
            throw new InvalidDataException($"Invalid pool in {index}");
        string Word(int offset)
        {
            int end = Array.IndexOf(pool,(byte)0,offset);
            if (end <= offset) throw new InvalidDataException("Invalid ADR1 string");
            return Encoding.UTF8.GetString(pool,offset,end-offset);
        }
        Pt Point() => ProjectPoint(addresses.ReadInt16(),addresses.ReadInt16());

        using var writer = new AddressWriter();
        int town = writer.Name(city), position = 0;
        for (int i = 0; i < count; ++i)
        {
            addresses.BaseStream.Position = 40 + i*12;
            string street = Word(addresses.ReadInt32());
            int first = addresses.ReadInt32();
            Pt center = Point();
            addresses.ReadInt32();
            int last = addresses.ReadInt32();
            if (first != position || last < first || last > total)
                throw new InvalidDataException("Invalid ADR1 house range");
            addresses.BaseStream.Position = houseStart + first*8;
            var numbers = new List<(string,Pt)>(last-first);
            for (int j = first; j < last; j++) numbers.Add((Word(addresses.ReadInt32()),Point()));
            writer.Add(writer.Name(street,false),town,center,numbers);
            position = last;
        }
        if (position != total) throw new InvalidDataException("Invalid ADR1 house count");
        writer.Save(Path.Combine(destination,"addresses.bin"),grid);

        Save(Path.Combine(destination,"map.bin"), w =>
        {
            w.Write("WLD1"u8);
            w.Write(1);
            WriteProjection(w,grid);
            w.Write(name);
            w.Write(start.X); w.Write(start.Y);
            w.Write(finish.X); w.Write(finish.Y);
            w.Write("m5"u8);
            w.Write(new byte[30]);
        });
        Save(Path.Combine(destination,"area.bin"), w =>
        {
            w.Write("POL1"u8); w.Write(1); w.Write(4);
            foreach (var (x,y) in new[] { (-16384,-12288), (16384,-12288), (16384,12288), (-16384,12288) })
            {
                Pt corner = ProjectPoint(x,y);
                w.Write(corner.X); w.Write(corner.Y);
            }
        });
        File.WriteAllText(Path.Combine(destination,"name.txt"),city+Environment.NewLine);
        File.Copy(Path.Combine(source,"MAP-LICENSE.txt"),Path.Combine(destination,"MAP-LICENSE.txt"),true);
    }

    public static void Run(string[] args)
    {
        string source = "build/m5/data", destination = "Vector/GPS_VEC", cities = null;
        for (int i = 0; i < args.Length; i++)
        {
            switch (args[i])
            {
                case "--source": source = args[++i]; break;
                case "--out": destination = args[++i]; break;
                case "--cities": cities = args[++i]; break;
                default: throw new ArgumentException($"Unknown argument {args[i]}");
            }
        }
        const string atlas="links/m5";
        string meta=Path.Combine(source,atlas,"seasons.bin");
        var profiles = new List<(string Dir, int Mode)> { (atlas,1), (atlas,2), (atlas,4) };
        bool update=profiles.Any(p => File.Exists(Path.Combine(source,p.Dir,$"roads{p.Mode}.bin")));
        if (update && !File.Exists(meta) && File.Exists(Path.Combine(destination,atlas,"seasons.bin")))
            throw new InvalidDataException("Rebuild both M5 seasons before updating seasonal maps.");
        if (File.Exists(meta))
        {
            using var season=new BinaryReader(File.OpenRead(meta));
            if (season.BaseStream.Length!=28 || !season.ReadBytes(4).AsSpan().SequenceEqual("SEAS"u8))
                throw new InvalidDataException("Invalid M5 season metadata");
            for(int i=0;i<6;i++)
            {
                int bytes=season.ReadInt32();
                if (i>=3 && bytes==0) continue;
                string dir=i<3 ? atlas : atlas+"/winter";
                int mode=1<<(i%3);
                string file=$"roads{mode}.bin";
                if (bytes<32 || new FileInfo(Path.Combine(source,dir,file)).Length!=bytes)
                    throw new InvalidDataException($"Invalid M5 season file {dir}/{file}");
                if (i>=3) profiles.Add((dir,mode));
            }
        }
        // Keep address-only refreshes and legacy MCZ2-only installations
        // working, but never mix previous OPT1 offsets with new road data.
        bool HasOptions(string folder) => profiles.Any(p =>
            File.Exists(Path.Combine(folder,p.Dir,$"opt{p.Mode}.bin")));
        bool options=update && (HasOptions(source) || HasOptions(destination));
        if (options)
            foreach (var (dir,mode) in profiles)
                Export.ValidateOptions(Path.Combine(source,dir,$"roads{mode}.bin"),
                                       Path.Combine(source,dir,$"opt{mode}.bin"),mode);
        Copy(source,destination,atlas,"map.bin","MAP-LICENSE.txt");
        foreach (var (dir,mode) in profiles)
        {
            Copy(source,destination,dir,$"roads{mode}.bin");
            if (options) Copy(source,destination,dir,$"opt{mode}.bin");
        }
        if (File.Exists(meta))
        {
            Copy(source,destination,atlas,"seasons.bin");
            // A previously seasonal profile can become identical year-round.
            string winter=Path.Combine(destination,atlas,"winter");
            if (Directory.Exists(winter))
                foreach (int mode in new[] {1,2,4})
                    if (!profiles.Contains((atlas+"/winter",mode)))
                    {
                        File.Delete(Path.Combine(winter,$"roads{mode}.bin"));
                        File.Delete(Path.Combine(winter,$"opt{mode}.bin"));
                    }
        }
        foreach (var extra in new[] { "transit.bin", "parking.bin" })
        {
            if (File.Exists(Path.Combine(source,atlas,extra))) Copy(source,destination,atlas,extra);
            else if (options) File.Delete(Path.Combine(destination,atlas,extra));
        }
        using var link = new BinaryReader(File.OpenRead(Path.Combine(destination,"links/m5/map.bin")));
        if (!link.ReadBytes(4).AsSpan().SequenceEqual("WLD1"u8)) throw new InvalidDataException("Expected a WLD1 link");
        link.BaseStream.Position = 8;
        Projection grid = ReadProjection(link);
        foreach (string region in HighwayAddresses.Regions.Keys)
            Copy(source,destination,"maps/"+region,"map.bin","area.bin","addresses.bin","name.txt","MAP-LICENSE.txt");
        foreach (string slug in new[] { "tolyatti","syzran" })
        {
            // --cities explicitly selects a matching GPS1/ADR1 pair. Otherwise
            // prefer the freshly built ADR1 for each city independently.
            string city = Path.Combine(cities ?? "tests/fixtures/maps",slug);
            string built = Path.Combine(source,"cities",slug,"addresses.bin");
            string index = cities == null && File.Exists(built) ? built : Path.Combine(city,"addresses.bin");
            ConvertCity(city,index,Path.Combine(destination,"maps",slug),grid);
        }
    }
}
