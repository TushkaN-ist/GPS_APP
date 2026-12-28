namespace Maps;

// Static public through access. The PSP graph has no time-dependent
// restrictions or destination-only edges. Specific OSM keys take priority.
internal static class Profiles
{
    internal const int Car = 1, Foot = 2, Bike = 4, All = Car | Foot | Bike;
    static readonly (int Mode, string[] Keys)[] Modes =
    [
        (Car, ["motorcar", "motor_vehicle", "vehicle", "access"]),
        (Foot, ["foot", "access"]),
        (Bike, ["bicycle", "vehicle", "access"])
    ];
    static readonly string[] Sidewalks = ["sidewalk", "sidewalk:both", "sidewalk:left", "sidewalk:right"];
    static readonly string[] Cycleways = ["cycleway", "cycleway:left", "cycleway:right", "cycleway:both"];

    internal static int RoadClass(string highway)
    {
        if (highway.EndsWith("_link", StringComparison.Ordinal)) highway = highway[..^5];
        return highway switch
        {
            "motorway" or "trunk" or "primary" => 5,
            "secondary" => 4,
            "tertiary" => 3,
            "residential" or "unclassified" or "living_street" or "road" => 2,
            "service" or "track" => 1,
            _ => 0
        };
    }

    internal static string AreaClass(Dictionary<string,string> tags)
    {
        if (tags.ContainsKey("building")) return "block";
        var use = tags.GetValueOrDefault("landuse");
        var natural = tags.GetValueOrDefault("natural");
        if (natural == "water" || use is "reservoir" or "basin" || tags.GetValueOrDefault("waterway") == "riverbank")
            return "water";
        if (use is "grass" or "meadow" or "forest" or "recreation_ground" or "cemetery"
            || natural is "wood" or "scrub" or "grassland"
            || tags.GetValueOrDefault("leisure") is "park" or "garden" or "pitch" or "playground")
            return "green";
        return use is "commercial" or "industrial" or "retail" or "garages" ? "industrial" : null;
    }

    static bool Yes(string value) => value is "yes" or "true" or "1";
    internal static bool WinterOnly(Dictionary<string,string> tags) =>
        Yes(tags.GetValueOrDefault("winter_road")) || Yes(tags.GetValueOrDefault("ice_road")) ||
        tags.GetValueOrDefault("seasonal") == "winter" ||
        tags.GetValueOrDefault("surface") is "ice" or "snow" or "ice_road";

    static bool Public(string value) => Yes(value) || value is "designated" or "permissive" or "official" or "discouraged";

    static bool Allows(Dictionary<string,string> tags, string[] keys, int mode, int defaults,
                       string direction = null, bool againstFlow = false)
    {
        bool normal = (defaults & mode) != 0 && !againstFlow;
        foreach (var key in keys)
        {
            string directional = direction != null ? tags.GetValueOrDefault(key + direction) : null;
            bool explicitDirection = !string.IsNullOrEmpty(directional);
            string value = explicitDirection ? directional : tags.GetValueOrDefault(key);
            if (value is null or "unknown") continue;
            if (!Public(value)) return false;
            // "vehicle=yes" cannot turn a path into a road or cancel one-way
            // traffic. An explicit bicycle:backward=yes can allow contraflow.
            if (key is "access" or "vehicle") return normal;
            return explicitDirection || !againstFlow;
        }
        return normal;
    }

    static string Oneway(Dictionary<string,string> tags, string[] keys, int mode)
    {
        foreach (string key in keys)
        {
            if (key == "access") break;
            if (tags.TryGetValue("oneway:" + key, out var one) && one.Length > 0) return one;
        }
        var road = tags["highway"];
        if (mode == Foot && road is not ("steps" or "footway")) return "no";
        bool implied = road == "motorway" || tags.GetValueOrDefault("junction") == "roundabout";
        var value = tags.GetValueOrDefault("oneway", implied ? "yes" : "no");
        if (mode == Bike && (Yes(value) || value is "-1" or "reverse"))
        {
            foreach (var key in Cycleways)
                if (tags.GetValueOrDefault(key)?.StartsWith("opposite", StringComparison.Ordinal) == true
                    || tags.GetValueOrDefault(key + ":oneway") == "no") return "no";
        }
        return value;
    }

    internal static (int forward, int backward) Directions(Dictionary<string,string> tags)
    {
        int defaults = tags.GetValueOrDefault("highway") switch
        {
            "trunk" or "trunk_link" or "primary" or "primary_link" or "secondary" or "secondary_link"
                or "tertiary" or "tertiary_link" or "unclassified" or "residential" or "living_street" or "service" => All,
            "motorway" or "motorway_link" => Car,
            "track" or "path" => Foot | Bike,
            "cycleway" => Bike,
            "footway" or "pedestrian" or "steps" => Foot,
            "bridleway" or "busway" => 0,
            _ => -1
        };
        if (defaults < 0 || Yes(tags.GetValueOrDefault("area")) || Yes(tags.GetValueOrDefault("impassable"))
            || tags.GetValueOrDefault("smoothness") == "impassable") return (0, 0);
        if (Yes(tags.GetValueOrDefault("motorroad"))) defaults &= Car;
        if (tags.GetValueOrDefault("service") == "emergency_access") defaults &= ~Car;
        bool separate = false, included = false;
        foreach (var key in Sidewalks)
        {
            string value = tags.GetValueOrDefault(key);
            separate |= value == "separate";
            included |= value is "yes" or "left" or "right" or "both";
        }
        if (separate && !included) defaults &= ~Foot;

        int forward = 0, backward = 0;
        foreach (var (mode, keys) in Modes)
        {
            var flow = Oneway(tags, keys, mode);
            if (flow is "reversible" or "alternating") continue;
            if (Allows(tags, keys, mode, defaults, ":forward", flow is "-1" or "reverse")) forward |= mode;
            if (Allows(tags, keys, mode, defaults, ":backward", Yes(flow))) backward |= mode;
        }
        return (forward, backward);
    }

    internal static int NodeAccess(Dictionary<string,string> tags)
    {
        if (Yes(tags.GetValueOrDefault("locked")) || Yes(tags.GetValueOrDefault("impassable"))) return 0;
        int defaults = tags.GetValueOrDefault("barrier") switch
        {
            "wall" or "fence" or "ditch" or "debris" or "fallen_tree" or "yes" => -1,
            "bollard" or "block" or "chain" or "bus_trap" => Foot | Bike,
            "stile" or "turnstile" or "kissing_gate" or "wicket_gate" or "cycle_barrier" => Foot,
            "gate" or "sliding_gate" or "lift_gate" or "swing_gate" =>
                Public(tags.GetValueOrDefault("access")) || Yes(tags.GetValueOrDefault("open")) ? All : Foot | Bike,
            _ => All
        };
        if (defaults < 0) return 0;
        int mask = 0;
        foreach (var (mode, keys) in Modes)
            if (Allows(tags, keys, mode, defaults)) mask |= mode;
        return mask;
    }
}
