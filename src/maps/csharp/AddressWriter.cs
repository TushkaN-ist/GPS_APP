using System.Text;
using Pt = (int X,int Y);

namespace Maps;

// ADR2 stores just the name table and the street directory in PSP memory.
// Each street owns a separate page of house positions and number strings.
internal sealed class AddressWriter : IDisposable
{
    readonly Dictionary<string,int> offsets = [];
    readonly BinaryWriter names = new(new MemoryStream());
    readonly BinaryWriter streets = new(new MemoryStream());
    readonly BinaryWriter pages = new(new MemoryStream());
    int largest = 1, maximum, total;
    const int Budget = 3584 * 1024;

    static byte[] DisplayText(string text)
    {
        if (text.Length == 0 || text.Any(char.IsControl) || text.EnumerateRunes().Count() > 255)
            throw new InvalidDataException($"Invalid address label: {text}");
        return Encoding.UTF8.GetBytes(text);
    }

    public int Name(string text, bool deduplicate = true)
    {
        if (deduplicate && offsets.TryGetValue(text,out int offset)) return offset;
        offset = (int)names.BaseStream.Position;
        if (deduplicate) offsets.Add(text,offset);
        // The search key uses single-byte Cyrillic (CP1251), ASCII and spaces.
        bool started = false, separator = false;
        foreach (char c in Addresses.Fold(text))
        {
            if (c is not (>= 'а' and <= 'я' or >= 'a' and <= 'z' or >= '0' and <= '9'))
            {
                separator = started;
                continue;
            }
            if (separator) names.Write((byte)' ');
            names.Write(c >= 'а' ? (byte)(c-'а'+0xe0) : (byte)c);
            separator = false;
            started = true;
        }
        names.Write((byte)0);
        names.Write(DisplayText(text));
        names.Write((byte)0);
        return offset;
    }

    public void Add(int name, int town, Pt center, List<(string Number, Pt Point)> houses)
    {
        streets.Write(name);
        streets.Write(town);
        streets.Write((int)pages.BaseStream.Position);
        pages.Write(center.X);
        pages.Write(center.Y);
        pages.Write(houses.Count);
        long sizePosition = pages.BaseStream.Position;
        pages.Write(0);
        long poolStart = pages.BaseStream.Position + houses.Count*12;
        int bytes = 0;
        foreach (var (number,point) in houses)
        {
            pages.Write(bytes);
            pages.Write(point.X);
            pages.Write(point.Y);
            long next = pages.BaseStream.Position;
            pages.BaseStream.Position = poolStart+bytes;
            var raw = DisplayText(number);
            pages.Write(raw);
            pages.Write((byte)0);
            bytes += raw.Length+1;
            pages.BaseStream.Position = next;
        }
        pages.BaseStream.Position = sizePosition;
        pages.Write(bytes);
        pages.BaseStream.Position = poolStart+bytes;
        largest = Math.Max(largest,bytes+12*houses.Count);
        maximum = Math.Max(maximum,houses.Count);
        total += houses.Count;
    }

    public void Save(string path, Projection projection)
    {
        int count = (int)streets.BaseStream.Length/12;
        streets.Write(0);
        streets.Write(0);
        streets.Write((int)pages.BaseStream.Length);
        long usage = streets.BaseStream.Length + names.BaseStream.Length + largest + 4L*Math.Max(count,maximum+1);
        Console.WriteLine($"{count} streets, {total} houses, {names.BaseStream.Length} dictionary bytes, " +
            $"{largest} max page bytes, PSP {usage} bytes");
        if (count is < 1 or > 200000 || usage > Budget || largest > 1024*1024 ||
            total > 10000000 || pages.BaseStream.Length > 512L*1024*1024)
            throw new InvalidDataException("Адресный индекс превышает лимит памяти PSP (3,5 МиБ). Выберите меньший набор исходных данных.");

        Addresses.Save(path, writer =>
        {
            writer.Write("ADR2"u8);
            writer.Write(count);
            writer.Write(total);
            writer.Write((int)names.BaseStream.Length);
            Addresses.WriteProjection(writer,projection);
            writer.Write((int)pages.BaseStream.Length);
            writer.Write(largest);
            writer.Write(maximum);
            writer.Write(0);
            ((MemoryStream)streets.BaseStream).WriteTo(writer.BaseStream);
            ((MemoryStream)names.BaseStream).WriteTo(writer.BaseStream);
            ((MemoryStream)pages.BaseStream).WriteTo(writer.BaseStream);
        });
    }

    public void Dispose()
    {
        names.Dispose();
        streets.Dispose();
        pages.Dispose();
    }
}
