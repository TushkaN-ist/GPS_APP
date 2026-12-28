namespace Maps;

internal enum RoadSeason { Summer = 1, Winter = 2 }

// Two static graphs cannot evaluate a date range, a vehicle's weight or the
// current state of the ice. Never use a conditional grant to open a closed way.
internal static class SeasonRoads
{
    internal static bool HasConditional(Dictionary<string,string> tags)
    {
        foreach (var (key, _) in tags)
            if (key.EndsWith(":conditional", StringComparison.Ordinal)) return true;
        return false;
    }

    // Some tracks use the road class in ice_road instead of the usual "yes".
    static bool IceClass(Dictionary<string,string> tags) =>
        tags.TryGetValue("ice_road", out string ice) &&
        ice is not ("" or "no" or "false" or "0") && ice == tags.GetValueOrDefault("highway");

    internal static bool WinterOnly(Dictionary<string,string> tags) =>
        Profiles.WinterOnly(tags) || IceClass(tags);

    internal static bool MayChange(Dictionary<string,string> tags) =>
        tags.GetValueOrDefault("route") == "ferry" ||
        tags.ContainsKey("highway") && (WinterOnly(tags) || SummerOnly(tags) || HasConditional(tags));

    internal static bool SummerOnly(Dictionary<string,string> tags)
    {
        if (tags.GetValueOrDefault("summer_road") is "yes" or "1" or "true") return true;
        if (!tags.TryGetValue("seasonal", out var season)) return false;
        if (season is "summer" or "no_snow") return true;
        if (!season.Contains("summer", StringComparison.Ordinal)) return false;
        return season.Split([';', ',', '/'], StringSplitOptions.TrimEntries)
            .All(s => s is "spring" or "summer" or "autumn" or "fall");
    }

    static int Restrictions(Dictionary<string,string> tags, RoadSeason season)
    {
        int mask = 0;
        string blocked = season == RoadSeason.Winter ? "winter" : "summer";
        foreach (var (key, value) in tags)
        {
            if (!key.EndsWith(":conditional", StringComparison.Ordinal)
                || !value.Contains(blocked, StringComparison.OrdinalIgnoreCase)) continue;
            int modes = key switch
            {
                "access:conditional" => Profiles.All,
                "vehicle:conditional" => Profiles.Car | Profiles.Bike,
                "motor_vehicle:conditional" or "motorcar:conditional" => Profiles.Car,
                "foot:conditional" => Profiles.Foot,
                "bicycle:conditional" => Profiles.Bike,
                _ => 0
            };
            foreach (var rule in value.Split(';'))
            {
                int at = rule.IndexOf('@');
                if (at < 0 || !rule[(at+1)..].Trim(' ', '(', ')').Equals(blocked, StringComparison.OrdinalIgnoreCase)) continue;
                if (rule[..at].Trim() is "no" or "private" or "customers" or "destination") mask |= modes;
            }
        }
        return mask;
    }

    internal static int NodeAccess(Dictionary<string,string> tags, RoadSeason season) =>
        Profiles.NodeAccess(tags) & ~Restrictions(tags, season);

    internal static (int forward, int backward) Directions(Dictionary<string,string> tags, RoadSeason season, out int kind)
    {
        kind = 0;
        bool road = tags.TryGetValue("highway", out var highway);
        bool ferry = tags.GetValueOrDefault("route") == "ferry";
        if (!road && !ferry) return default;
        if (ferry)
        {
            // seasonal=winter alone could describe the ferry's sailing season.
            // A ferry without evidence of an ice road belongs to the reviewed
            // ferry catalogue, even if somebody also supplied a highway tag.
            if (season != RoadSeason.Winter ||
                tags.GetValueOrDefault("ice_road") is not ("yes" or "1" or "true") &&
                tags.GetValueOrDefault("winter_road") is not ("yes" or "1" or "true") &&
                !IceClass(tags)) return default;
        }
        if (season == RoadSeason.Summer && WinterOnly(tags) ||
            season == RoadSeason.Winter && SummerOnly(tags)) return default;
        // A vehicle designation cannot establish that an ice road with a
        // conditional date / weight limit is currently open to traffic.
        if (tags.GetValueOrDefault("access") == "no" && tags.ContainsKey("access:conditional") &&
            WinterOnly(tags)) return default;
        int modes = Profiles.All;
        if (!road)
        {
            // A shared ferry/ice alignment is a road only in the winter graph.
            // With no road classification, require explicit per-mode access.
            highway = tags.GetValueOrDefault("ferry");
            if (highway is null or "yes")
            {
                modes = 0;
                bool Specified(string key) => tags.TryGetValue(key, out string value) && value != "unknown";
                if (Specified("motorcar") || Specified("motor_vehicle")) modes |= Profiles.Car;
                if (Specified("foot")) modes |= Profiles.Foot;
                if (Specified("bicycle")) modes |= Profiles.Bike;
                if (modes == 0) return default;
                highway = "unclassified";
            }
            tags = new(tags) { ["highway"] = highway };
        }
        var (forward, backward) = Profiles.Directions(tags);
        if ((forward | backward) == 0) return default;
        modes &= ~Restrictions(tags, season);
        kind = Profiles.RoadClass(highway);
        return (forward & modes, backward & modes);
    }
}
