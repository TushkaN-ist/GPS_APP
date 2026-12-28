using static Maps.Profiles;

namespace Maps;

internal static class RoutingTests
{
    static Dictionary<string, string> Tags(string text)
    {
        var tags = new Dictionary<string, string>();
        foreach (var tag in text.Split(' ', StringSplitOptions.RemoveEmptyEntries))
        {
            var fields = tag.Split('=', 2);
            tags[fields[0]] = fields[1];
        }
        return tags;
    }

    static void Way(string text, int forward, int? backward = null)
    {
        var actual = Directions(Tags(text));
        if (actual != (forward, backward ?? forward))
            throw new Exception($"Unexpected access {actual} for way {text}.");
    }

    static void Node(string text, int expected)
    {
        int actual = NodeAccess(Tags(text));
        if (actual != expected) throw new Exception($"Unexpected node access {actual} for {text}.");
    }

    public static void Run()
    {
        foreach (string text in new[] { "surface=gravel", "surface=compacted", "surface=ground",
                                        "highway=track", "tracktype=grade2", "tracktype=grade5" })
            if (!RoadTags.Dirt(Tags(text))) throw new Exception($"Missing unpaved surface: {text}");
        foreach (string text in new[] { "highway=track surface=asphalt", "highway=track tracktype=grade1",
                                        "surface=paving_stones", "highway=path", "surface=unknown" })
            if (RoadTags.Dirt(Tags(text))) throw new Exception($"Unexpected unpaved surface: {text}");
        foreach (var (text, forward, backward) in new[] {
            ("highway=toll_gantry", Car, Car),
            ("barrier=toll_booth toll=no", 0, 0),
            ("toll=yes toll:foot=no toll:bicycle=no", Car, Car),
            ("toll:forward=yes toll:vehicle:forward=no", Foot, 0),
            ("toll:motor_vehicle:backward=yes toll:bicycle=yes", Bike, Car | Bike),
            ("toll=no toll:vehicle=yes toll:motorcar=no", Bike, Bike) })
            if (RoadTags.Toll(Tags(text), ":forward") != forward || RoadTags.Toll(Tags(text), ":backward") != backward)
                throw new Exception($"Wrong toll restriction: {text}");

        if ((Car, Foot, Bike, All) != (1, 2, 4, 7)) throw new Exception("Wrong PSP routing masks.");
        foreach (string highway in new[] { "trunk", "primary_link", "secondary", "residential", "living_street", "service" })
            Way("highway=" + highway, All);
        foreach (string highway in new[] { "pedestrian", "steps", "footway" })
            Way("highway=" + highway, Foot);
        Way("highway=cycleway", Bike);
        Way("highway=path", Foot | Bike);
        Way("highway=track", Foot | Bike);
        foreach (string text in new[] { "", "highway=construction construction=primary", "highway=proposed foot=yes",
                                        "highway=raceway", "highway=pedestrian area=yes", "highway=service impassable=yes" })
            Way(text, 0);
        foreach (string value in new[] { "no", "private", "permit", "customers", "destination", "delivery" })
            Way("highway=service access=" + value, 0);
        Way("highway=service access=permissive", All);
        Way("highway=residential access=private foot=yes", Foot);
        const string restricted = "highway=residential access=private vehicle=yes motor_vehicle=no";
        Way(restricted, Bike);
        Way(restricted + " motorcar=yes", Car | Bike);
        Way("highway=footway access=yes", Foot);
        Way("highway=footway access=yes bicycle=designated", Foot | Bike);
        Way("highway=path bicycle=dismount", Foot);
        Way("highway=trunk motorroad=yes", Car);
        Way("highway=trunk bicycle=use_sidepath foot=no", Car);
        const string separate = "highway=trunk sidewalk:right=separate";
        Way(separate + " sidewalk:left=no", Car | Bike);
        Way(separate + " sidewalk:left=yes", All);
        Way(separate + " sidewalk:left=no foot=yes", All);

        Way("highway=secondary oneway=yes", All, Foot);
        Way("highway=secondary oneway=-1", Foot, All);
        Way("highway=secondary oneway=reversible", Foot);
        Way("highway=secondary junction=roundabout", All, Foot);
        Way("highway=secondary junction=roundabout oneway=no", All);
        Way("highway=motorway", Car, 0);
        Way("highway=motorway oneway=no", Car);
        const string street = "highway=residential oneway=yes ";
        foreach (var exception in new[] { "oneway:bicycle=no", "cycleway=opposite_lane", "cycleway:left:oneway=no", "bicycle:backward=yes" })
            Way(street + exception, All, Foot | Bike);
        Way(street + "oneway:bicycle=-1", Car | Foot, Foot | Bike);
        Way(street + "oneway:motor_vehicle=no", All, Car | Foot);
        Way(street + "oneway:foot=yes", All, 0);
        Way(street + "foot:forward=no", Car | Bike, Foot);
        Way(street + "bicycle=no oneway:bicycle=no", Car | Foot, Foot);
        Way("highway=steps oneway=-1", 0, Foot);

        Node("barrier=entrance", All);
        Node("barrier=bollard", Foot | Bike);
        Node("barrier=lift_gate", Foot | Bike);
        Node("barrier=cycle_barrier", Foot);
        Node("barrier=stile", Foot);
        Node("barrier=wall", 0);
        Node("barrier=fence", 0);
        Node("", All);
        Node("motor_vehicle=no", Foot | Bike);
        Node("vehicle=no bicycle=yes", Foot | Bike);
        Node("barrier=gate locked=yes", 0);
        Node("barrier=gate access=yes", All);
        Node("barrier=gate access=private foot=yes", Foot);
        Node("barrier=gate access=no", 0);

        // Ways 10, 20 and 30 meet at node 1. Way 10 continues through it.
        var turns = new RoadsTurns(new() { [101] = 1 }, 5);
        turns.Record(0, 0, 1, 10, All);
        turns.Record(1, 1, 0, 10, All);
        turns.Record(2, 1, 2, 10, All);
        turns.Record(3, 1, 3, 20, Car | Bike);
        turns.Record(4, 1, 4, 30, Foot);
        var rules = new[] { Bike, Car, Foot }.Select(m => new TurnRule(101, 10, 20, "no_left_turn", m));
        if (!turns.Bans(rules).SequenceEqual([(0, 3, Car | Bike)]))
            throw new Exception("Turn bans must merge and filter mode masks.");
        if (!turns.Bans([new(101, 10, 10, "no_u_turn", Car)]).SequenceEqual([(0, 1, Car)]))
            throw new Exception("A U-turn ban must allow through traffic.");
        if (!turns.Bans([new(101, 10, 20, "only_right_turn", Car | Bike)]).SequenceEqual([(0, 1, Car | Bike), (0, 2, Car | Bike)]))
            throw new Exception("Only-turn restrictions must block other exits.");
        var rel = new OsmRelation(900, [new(10, 'w', "from"), new(101, 'n', "via"), new(20, 'w', "to")],
            Tags("type=restriction restriction=no_left_turn restriction:bicycle=only_right_turn"));
        if (!turns.Bans(RoadsTurns.Restrictions(rel)).SequenceEqual([(0, 1, Bike), (0, 2, Bike), (0, 3, Car)]))
            throw new Exception("Mode-specific relation tags should override the base restriction.");
        rel.Tags.Remove("restriction:bicycle");
        rel.Tags.Add("except", "motorcar;bicycle");
        if (RoadsTurns.Restrictions(rel).Any()) throw new Exception("Ignored vehicle exception.");
        Console.WriteLine("OSM profile and turn restriction tests passed.");
    }
}
