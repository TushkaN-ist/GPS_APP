namespace Maps;

internal readonly record struct TurnRule(long Via, long Source, long Target, string Kind, int Modes);

// Index only arcs touching a via node. An edge number refers to the final
// (source-sorted) graph. Both GPS1 and region_ch use this convention.
internal sealed class RoadsTurns
{
    static readonly (string Key, int Mask)[] Overrides =
    [
        ("bicycle", Profiles.Bike), ("motor_vehicle", Profiles.Car),
        ("motorcar", Profiles.Car), ("foot", Profiles.Foot)
    ];

    internal static IEnumerable<TurnRule> Restrictions(OsmRelation relation)
    {
        if (relation.Members.Length != 3 || relation.Tags.GetValueOrDefault("type") != "restriction")
            yield break;
        long? via = null, from = null, to = null;
        foreach (var member in relation.Members)
        {
            switch (member.Type, member.Role)
            {
                case ('n', "via"): via = member.Id; break;
                case ('w', "from"): from = member.Id; break;
                case ('w', "to"): to = member.Id; break;
            }
        }
        if (!via.HasValue || !from.HasValue || !to.HasValue) yield break;
        int modes = Profiles.Car | Profiles.Bike;
        var exceptions = relation.Tags.GetValueOrDefault("except", "").Split(';');
        foreach (var (key, mask) in Overrides)
        {
            if (relation.Tags.TryGetValue("restriction:" + key, out var value))
            {
                modes &= ~mask;
                yield return new(via.Value, from.Value, to.Value, value, mask);
            }
            else if (exceptions.Contains(key)) modes &= ~mask;
        }
        if (modes != 0 && relation.Tags.TryGetValue("restriction", out var kind))
            yield return new(via.Value, from.Value, to.Value, kind, modes);
    }

    readonly record struct Arc(int Index, int Other, long Way, int Modes);
    readonly Dictionary<(int Node, long Way), List<Arc>> incoming = new();
    readonly Dictionary<int, List<Arc>> outgoing = new();
    readonly Dictionary<long, int> nodes;
    readonly bool[] via;

    internal RoadsTurns(Dictionary<long, int> nodes, int count)
    {
        this.nodes = nodes;
        via = new bool[count];
        foreach (int id in nodes.Values) via[id] = true;
    }

    internal void Record(int index, int from, int to, long way, int modes)
    {
        if (via[to])
        {
            if (!incoming.TryGetValue((to, way), out var list)) incoming[(to, way)] = list = new();
            list.Add(new(index, from, way, modes));
        }
        if (via[from])
        {
            if (!outgoing.TryGetValue(from, out var list)) outgoing[from] = list = new();
            list.Add(new(index, to, way, modes));
        }
    }

    internal (int In, int Out, int Modes)[] Bans(IEnumerable<TurnRule> rules)
    {
        var bans = new Dictionary<(int In, int Out), int>();
        foreach (var rule in rules)
        {
            bool prohibited = rule.Kind.StartsWith("no_", StringComparison.Ordinal);
            if (!prohibited && !rule.Kind.StartsWith("only_", StringComparison.Ordinal)) continue;
            if (!nodes.TryGetValue(rule.Via, out int node)
                || !incoming.TryGetValue((node, rule.Source), out var arrivals)
                || !outgoing.TryGetValue(node, out var departures)) continue;
            bool reverse = rule.Source == rule.Target && rule.Kind.EndsWith("u_turn", StringComparison.Ordinal);
            foreach (var a in arrivals)
            foreach (var b in departures)
            {
                bool matches = rule.Target == b.Way && (!reverse || a.Other == b.Other);
                int modes = rule.Modes & a.Modes & b.Modes;
                var pair = (a.Index, b.Index);
                if (matches == prohibited && modes != 0) bans[pair] = bans.GetValueOrDefault(pair) | modes;
            }
        }
        return bans.Select(b => (b.Key.In, b.Key.Out, b.Value)).Order().ToArray();
    }
}
