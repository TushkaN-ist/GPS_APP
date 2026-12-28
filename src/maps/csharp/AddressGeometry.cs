using Pt = (int X, int Y);

namespace Maps;

// A business mapped inside an addressed building is not a second house.
// Only match POI nodes to actual closed footprints with the same address.
// Retain the projected rings across input files until all nodes are known.
internal sealed class AddressBuildings
{
    readonly List<int> businesses = [];
    readonly List<(int Row,Pt[] Outer,Pt[][] Holes)> buildings = [];

    public static bool IsBuilding(Dictionary<string,string> tags) =>
        tags.TryGetValue("building",out var kind) && kind != "no";

    public void Add(int row,Dictionary<string,string> tags,Projection grid,Pt[] way,OsmArea area)
    {
        if (!IsBuilding(tags))
        {
            if (way == null && area == null && !tags.ContainsKey("building:part") &&
                (tags.ContainsKey("shop") || tags.ContainsKey("amenity") || tags.ContainsKey("office") ||
                 tags.ContainsKey("tourism") || tags.ContainsKey("leisure") || tags.ContainsKey("craft") ||
                 tags.ContainsKey("healthcare")))
                businesses.Add(row);
            return;
        }
        if (way != null && way.Length >= 4 && way[0] == way[^1])
            buildings.Add((row,way,[]));
        if (area != null)
            foreach (var poly in area.Polygons)
            {
                var outer = Addresses.Project(poly.Outer,grid);
                var holes = poly.Holes.Select(r => Addresses.Project(r,grid)).ToArray();
                if (outer.Length >= 4 && outer[0] == outer[^1] && holes.All(h => h.Length >= 4 && h[0] == h[^1]))
                    buildings.Add((row,outer,holes));
            }
    }

    public void Merge<T>(List<T> rows,Func<T,(string Street,string Number,string Town,Pt Point)> address,
        Func<T,bool> hasCity = null, AddressBoundary within = null)
    {
        var candidates = businesses.ToLookup(i =>
        {
            var a = address(rows[i]);
            return (a.Street,a.Number);
        });
        var covered = new HashSet<int>();
        foreach (var (index,outer,holes) in buildings)
        {
            var building = address(rows[index]);
            var matches = candidates[(building.Street,building.Number)];
            if (within != null && !within.Inside(building.Point)) continue;
            AddressBoundary shape = null;
            foreach (int i in matches)
            {
                if (covered.Contains(i)) continue;
                var node = address(rows[i]);
                // A guessed town on a POI must not override an explicit
                // building address at the very same position.
                if (building.Town != node.Town && !(building.Point == node.Point &&
                    hasCity != null && hasCity(rows[index]) && !hasCity(rows[i]))) continue;
                shape ??= new AddressBoundary([outer,..holes]);
                if (shape.Inside(node.Point,true)) covered.Add(i);
            }
        }
        if (covered.Count > 0)
        {
            int ordinal = 0;
            rows.RemoveAll(_ => covered.Contains(ordinal++));
            Console.WriteLine($"{covered.Count} businesses inside buildings with the same address");
        }
        businesses.Clear();
        buildings.Clear();
        buildings.TrimExcess();
    }
}

// Index boundary edges by horizontal strip. A house usually needs a handful
// of line tests, even inside a city with thousands of boundary vertices.
internal sealed class AddressBoundary
{
    readonly Dictionary<int,List<(Pt A,Pt B)>> strips = [];
    public readonly int MinX, MinY, MaxX, MaxY;
    public readonly long Area;

    public AddressBoundary(List<Pt[]> rings)
    {
        MinX = MinY = int.MaxValue;
        MaxX = MaxY = int.MinValue;
        for (int j = 0; j < rings.Count; ++j)
        {
            var ring = rings[j];
            if (ring.Length < 4 || ring[0] != ring[^1]) throw new InvalidDataException("Open address ring");
            long area = 0;
            for (int i = 1; i < ring.Length; ++i)
            {
                Pt a = ring[i-1], b = ring[i];
                MinX = Math.Min(MinX,a.X);
                MaxX = Math.Max(MaxX,a.X);
                MinY = Math.Min(MinY,a.Y);
                MaxY = Math.Max(MaxY,a.Y);
                area += (long)a.X*b.Y - (long)b.X*a.Y;
                if (b.Y < a.Y) (a,b) = (b,a);
                for (int row = a.Y >> 8; row <= b.Y >> 8; ++row)
                {
                    if (!strips.TryGetValue(row, out var edges)) strips[row] = edges = [];
                    edges.Add((a,b));
                }
            }
            Area += j == 0 ? Math.Abs(area) : -Math.Abs(area);
        }
    }

    // Regional locality lookup excludes points on the border (strict).
    // For GPS1 the historical even-odd rule is used, including interior holes.
    public bool Inside(Pt p, bool strict = false)
    {
        if (p.X < MinX || p.X > MaxX || p.Y < MinY || p.Y > MaxY ||
            !strips.TryGetValue(p.Y >> 8,out var edges)) return false;
        bool odd = false;
        foreach (var (a,b) in edges)
        {
            if (p.Y < a.Y || p.Y > b.Y) continue;
            long cross = (long)(p.Y-a.Y)*(b.X-a.X) - (long)(p.X-a.X)*(b.Y-a.Y);
            if (strict && cross == 0 && p.X >= Math.Min(a.X,b.X) && p.X <= Math.Max(a.X,b.X)) return false;
            if (p.Y < b.Y && cross > 0) odd = !odd;
        }
        return odd;
    }
}

internal readonly record struct AddressPlace(string Name, Pt Point);

// Median-split k-d tree for the nearest place point and the nearest major city.
internal sealed class AddressPoints
{
    readonly AddressPlace[] points;
    static readonly IComparer<AddressPlace>[] order =
    [
        Comparer<AddressPlace>.Create((a,b) => a.Point.X.CompareTo(b.Point.X)),
        Comparer<AddressPlace>.Create((a,b) => a.Point.Y.CompareTo(b.Point.Y))
    ];

    public AddressPoints(IEnumerable<AddressPlace> items)
    {
        points = items.ToArray();
        Divide(0,points.Length,0);
    }

    void Divide(int start,int end,int axis)
    {
        if (end-start < 2) return;
        Array.Sort(points,start,end-start,order[axis]);
        int mid = (start+end)/2;
        Divide(start,mid,1-axis);
        Divide(mid+1,end,1-axis);
    }

    public (AddressPlace Place,double Distance) Nearest(Pt p)
    {
        double best = double.PositiveInfinity;
        AddressPlace place = default;
        void Query(int start,int end,int axis)
        {
            if (start >= end) return;
            int mid = (start+end)/2;
            var point = points[mid];
            double dx = p.X-point.Point.X, dy = p.Y-point.Point.Y, distance = dx*dx+dy*dy;
            if (distance < best)
            {
                best = distance;
                place = point;
            }
            double delta = axis == 0 ? dx : dy;
            if (delta <= 0) Query(start,mid,1-axis);
            else Query(mid+1,end,1-axis);
            if (delta*delta < best)
            {
                if (delta <= 0) Query(mid+1,end,1-axis);
                else Query(start,mid,1-axis);
            }
        }
        Query(0,points.Length,0);
        return (place,Math.Sqrt(best));
    }
}
