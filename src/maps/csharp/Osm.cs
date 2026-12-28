namespace Maps;

internal readonly record struct Projection(double Lat, double Lon, double Scale)
{
    public Projection(double lat, double lon) : this(lat, lon, 111320 * Math.Cos(lat * (Math.PI / 180))) { }
    public (int X, int Y) Project(double lat, double lon) =>
        (checked((int)Math.Round((lon - Lon) * Scale)), checked((int)Math.Round((Lat - lat) * 111320)));
}

internal readonly record struct OsmPoint(long Id, double Lat, double Lon)
{
    public bool Valid => Lat is >= -90 and <= 90 && Lon is >= -180 and <= 180;
}
internal sealed record OsmNode(long Id, double Lat, double Lon, Dictionary<string,string> Tags);
internal sealed record OsmWay(long Id, OsmPoint[] Nodes, Dictionary<string,string> Tags);
internal readonly record struct OsmMember(long Id, char Type, string Role);
internal sealed record OsmRelation(long Id, OsmMember[] Members, Dictionary<string,string> Tags);
internal sealed record OsmPolygon(OsmPoint[] Outer, OsmPoint[][] Holes);
internal sealed record OsmArea(long Id, bool FromWay, OsmPolygon[] Polygons, Dictionary<string,string> Tags);

internal sealed class Osm
{
    private Action<OsmNode> node;
    private Action<OsmWay> way;
    private Action<OsmRelation> relation;
    private HashSet<long> nodeIds, wayIds, relationIds;
    private bool untagged;
    private Areas areas;
    private readonly List<OsmArea> completed = new();
    private Action<OsmArea> reportArea;
    // Positions at OSM's 10^-7 degree resolution. No tag dictionaries retained per node.
    private Dictionary<long, (int Lat, int Lon)> locations;
    private long latOffset, lonOffset;
    private int granularity;
    private readonly List<string> table = new();
    private readonly List<OsmPoint> points = new();
    private readonly List<OsmMember> members = new();

    internal static PbfHeader Header(string path)
    {
        using var file = new PbfReader(path);
        return file.Header();
    }

    public static void Read(string path, Action<OsmNode> node = null, Action<OsmWay> way = null,
        Action<OsmRelation> relation = null, Action<OsmArea> area = null, bool locations = true,
        bool untaggedNodes = false, Func<Dictionary<string,string>, bool> areaFilter = null,
        HashSet<long> nodeIds = null, HashSet<long> wayIds = null, HashSet<long> relationIds = null)
    {
        var reader = new Osm();
        if (area != null)
        {
            // Relations follow their ways in sorted extracts. First identify just the
            // members needed for multipolygons, then finish a ring at its last way.
            reader.reportArea = area;
            reader.areas = new Areas(reader.completed.Add, areaFilter);
            new Osm { relation = reader.areas.Register }.Scan(path);
        }
        reader.node = node;
        reader.way = way;
        reader.relation = relation;
        reader.untagged = untaggedNodes || nodeIds != null;
        reader.nodeIds = nodeIds;
        reader.wayIds = wayIds;
        reader.relationIds = relationIds;
        if (area != null || (locations && way != null)) reader.locations = new();
        reader.Scan(path);
    }

    private void Scan(string path)
    {
        using var file = new PbfReader(path);
        file.Header();
        while (file.Read(out var type, out var block))
        {
            if (type != "OSMData") continue;
            Block(block);
            // Process a block's ways before the areas they complete. This also
            // keeps deterministic tie-breaking between coincident addresses.
            foreach (var polygon in completed) reportArea(polygon);
            completed.Clear();
        }
    }

    private void Block(ReadOnlySpan<byte> block)
    {
        var reader = new Wire(block);
        ReadOnlySpan<byte> strings = default;
        latOffset = lonOffset = 0;
        granularity = 100;
        while (reader.Next(out int field))
        {
            switch (field)
            {
                case 1: strings = reader.Data; break;
                case 17: granularity = checked((int)reader.Number); break;
                case 19: latOffset = reader.Number; break;
                case 20: lonOffset = reader.Number; break;
            }
        }
        if (granularity <= 0) throw new InvalidDataException("Неверная сетка координат PBF.");
        table.Clear();
        reader = new Wire(block);
        while (reader.Next(out int field))
        {
            if (field != 2) continue;
            var group = new Wire(reader.Data);
            while (group.Next(out int kind))
            {
                if (kind is 1 or 2 && node == null && locations == null ||
                    kind == 3 && way == null && areas == null || kind == 4 && relation == null || kind > 4)
                    continue;
                if (table.Count == 0)
                {
                    var items = new Wire(strings);
                    while (items.Next(out int s)) if (s == 1) table.Add(items.Text);
                    if (table.Count == 0) throw new InvalidDataException("Нет таблицы строк PBF.");
                }
                if (kind == 2) Dense(group.Data);
                else Object(kind, group.Data);
            }
        }
    }

    private (int Lat, int Lon) Location(long lat, long lon)
    {
        checked
        {
            long y = latOffset + lat * granularity, x = lonOffset + lon * granularity;
            if (y is < -90000000000 or > 90000000000 || x is < -180000000000 or > 180000000000)
                throw new InvalidDataException("Координата PBF вне диапазона.");
            return ((int)(y / 100), (int)(x / 100));
        }
    }

    private void Node(long id, long lat, long lon, Dictionary<string,string> tags)
    {
        bool report = node != null && (untagged || tags?.Count > 0) && (nodeIds == null || nodeIds.Contains(id));
        if (locations == null && !report) return;
        var pos = Location(lat, lon);
        if (locations != null) locations[id] = pos;
        if (report) node(new(id, pos.Lat / 1e7, pos.Lon / 1e7, tags ?? new()));
    }

    private string StringAt(long index) => (ulong)index < (uint)table.Count
        ? table[(int)index] : throw new InvalidDataException("Индекс за границей таблицы строк PBF.");

    private void Dense(ReadOnlySpan<byte> bytes)
    {
        var item = new Wire(bytes);
        Wire ids = default, lats = default, lons = default, tags = default;
        while (item.Next(out int field))
        {
            switch (field)
            {
                case 1: ids = new(item.Data); break;
                case 8: lats = new(item.Data); break;
                case 9: lons = new(item.Data); break;
                case 10: tags = new(item.Data); break;
            }
        }
        long id = 0, lat = 0, lon = 0;
        while (ids.More)
        {
            id = checked(id + ids.Delta());
            lat = checked(lat + lats.Delta());
            lon = checked(lon + lons.Delta());
            Dictionary<string,string> values = null;
            while (node != null && tags.More)
            {
                long key = tags.Varint();
                if (key == 0) break;
                (values ??= new())[StringAt(key)] = StringAt(tags.Varint());
            }
            Node(id, lat, lon, values);
        }
        if (lats.More || lons.More || (node != null && tags.More))
            throw new InvalidDataException("Неверный размер массива узлов PBF.");
    }

    private void Object(int kind, ReadOnlySpan<byte> bytes)
    {
        var item = new Wire(bytes);
        long id = 0, lat = 0, lon = 0;
        Wire keys = default, values = default, refs = default, ids = default, types = default;
        while (item.Next(out int field))
        {
            switch (field)
            {
                case 1: id = kind == 1 ? item.Signed : item.Number; break;
                case 2: keys = new(item.Data); break;
                case 3: values = new(item.Data); break;
                case 8 when kind == 1: lat = item.Signed; break;
                case 9 when kind == 1: lon = item.Signed; break;
                case 8: refs = new(item.Data); break;
                case 9: ids = new(item.Data); break;
                case 10: types = new(item.Data); break;
            }
        }
        if (kind == 3 && wayIds != null && !wayIds.Contains(id) && areas == null ||
            kind == 4 && relationIds != null && !relationIds.Contains(id)) return;
        var tags = new Dictionary<string,string>();
        while (keys.More) tags[StringAt(keys.Varint())] = StringAt(values.Varint());
        if (values.More) throw new InvalidDataException("Непарные теги PBF.");
        if (kind == 1) { Node(id, lat, lon, tags); return; }
        long reference = 0;
        if (kind == 3)
        {
            bool inline = ids.More || types.More;
            points.Clear();
            while (refs.More)
            {
                reference = checked(reference + refs.Delta());
                (int Lat, int Lon) xy;
                if (inline)
                {
                    lat = checked(lat + ids.Delta());
                    lon = checked(lon + types.Delta());
                    xy = Location(lat, lon);
                }
                else if (locations == null || !locations.TryGetValue(reference, out xy))
                {
                    points.Add(new(reference, double.NaN, double.NaN));
                    continue;
                }
                points.Add(new(reference, xy.Lat / 1e7, xy.Lon / 1e7));
            }
            var line = new OsmWay(id, points.ToArray(), tags);
            if (wayIds == null || wayIds.Contains(id)) way?.Invoke(line);
            areas?.Add(line);
        }
        else
        {
            members.Clear();
            while (ids.More)
            {
                reference = checked(reference + ids.Delta());
                members.Add(new(reference, "nwr"[checked((int)types.Varint())], StringAt(refs.Varint())));
            }
            if (refs.More || types.More) throw new InvalidDataException("Непарные участники отношения PBF.");
            relation(new(id, members.ToArray(), tags));
        }
    }
}
