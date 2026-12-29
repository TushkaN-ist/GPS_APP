namespace Maps;

// Each automatic export is its own network. Never infer the members of
// the group by scanning an existing PSP installation.
internal static class ExportBorders
{
    internal static int Build(string stagingRoot,IReadOnlyList<(string Id,string Pbf)> parts,Action<int,string> progress)
    {
        string[] ids=parts.Select(p=>p.Id).Distinct().Order(StringComparer.Ordinal).ToArray();
        if (ids.Length is <2 or >128 || ids.Any(id=>id is null || id.Length is <5 or >31 ||
            !id.StartsWith("osm-",StringComparison.Ordinal) || id.Any(ch=>!char.IsAsciiLetterLower(ch) &&
            !char.IsAsciiDigit(ch) && ch!='-')))
            throw new InvalidDataException("Проверьте имена и количество частей карты.");
        string work=Path.Combine(stagingRoot,".border-work-"+Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(work);
        try
        {
            string candidates=BorderNodes.Collect(parts,work,progress);
            string links=Path.Combine(work,"links");
            int modes=BorderGraph.BuildGroup(stagingRoot,ids,candidates,links,progress);
            if (Directory.Exists(links)) Directory.Move(links,Path.Combine(stagingRoot,"links"));
            progress(100,modes==Profiles.All ? "Индексы переходов готовы" : "Часть маршрутов между картами недоступна");
            return modes;
        }
        finally { Directory.Delete(work,true); }
    }
}

internal static partial class BorderGraph
{
    // Reuse a region's matrix and its two lists of local labels when the
    // ordered port seeds, underlying graph and all visited OPT1 edits agree.
    // The global directory and CRC still belong to the requested variant.
    sealed class GroupCache
    {
        sealed record Section(string File,int[] Nodes,int Start,int Length,int Forward,int NForward,int Backward,int NBackward);
        readonly Dictionary<(string RoadFile,int Flags),Section> sections=new();

        public void Remember(string file,Region region,int end,int equivalent)
        {
            var section=new Section(file,region.Ports.Select(p=>p.Node).ToArray(),region.Matrix,end-region.Matrix,
                region.Forward-region.Matrix,region.NForward,region.Backward-region.Matrix,region.NBackward);
            for (int mask=0;mask<=7;mask++)
                if ((equivalent & (1<<mask))!=0) sections[(region.RoadFile,mask)]=section;
        }

        public bool Copy(BinaryWriter output,Region region,int flags)
        {
            if (!sections.TryGetValue((region.RoadFile,flags),out var section) ||
                !section.Nodes.SequenceEqual(region.Ports.Select(p=>p.Node))) return false;
            region.Matrix=Offset(output);
            region.Forward=checked(region.Matrix+section.Forward);
            region.NForward=section.NForward;
            region.Backward=checked(region.Matrix+section.Backward);
            region.NBackward=section.NBackward;
            using var input=File.OpenRead(section.File);
            input.Position=section.Start;
            byte[] buffer=System.Buffers.ArrayPool<byte>.Shared.Rent(128*1024);
            try
            {
                for (int remaining=section.Length;remaining>0;)
                {
                    int n=Math.Min(remaining,buffer.Length);
                    input.ReadExactly(buffer.AsSpan(0,n));
                    output.Write(buffer,0,n);
                    remaining-=n;
                }
            }
            finally { System.Buffers.ArrayPool<byte>.Shared.Return(buffer); }
            return true;
        }
    }

    // Test the graph of verified part-to-part crossings. Actual point-to-point
    // routes still depend on local one-way streets and user restrictions.
    static bool Connected(Region[] regions)
    {
        var seen=new HashSet<Region>{regions[0]};
        var pending=new Queue<Region>();
        pending.Enqueue(regions[0]);
        while (pending.TryDequeue(out var current))
            foreach (var port in current.Ports)
                if (seen.Add(port.Peer.Region)) pending.Enqueue(port.Peer.Region);
        return seen.Count==regions.Length;
    }

    internal static int BuildGroup(string game,string[] ids,string candidates,string links,Action<int,string> progress)
    {
        int step=0,summerModes=0,winterModes=0;
        foreach (var (mode,name) in new[]{(Profiles.Car,"автомобиль"),(Profiles.Foot,"пешком"),(Profiles.Bike,"велосипед")})
        {
            var cache=new GroupCache();
            foreach (bool winter in new[]{false,true})
            {
                var regions=ids.Select(id=>ReadRegion(Path.Combine(game,"maps",id))).ToArray();
                foreach (var region in regions) region.SelectProfile(mode,winter);
                var crossings=ReadCandidates(regions,candidates,mode);
                int count=crossings.Count==0 ? 0 : Match(regions,crossings,mode);
                if (count==0)
                {
                    step+=8;
                    progress(40+59*step/48,$"Нет общих узлов · {name} · {(winter ? "зима" : "лето")}");
                    continue;
                }
                if (!Connected(regions))
                    progress(40+59*step/48,$"Не все части связаны · {name} · {(winter ? "зима" : "лето")}");
                else if (winter) winterModes|=mode;
                else summerModes|=mode;
                for (int flags=0;flags<=7;flags++)
                {
                    progress(40+59*step/48,$"Связи между картами · {step+1}/48");
                    step++;
                    string directory=Path.Combine(links,winter ? "winter" : "",flags==0 ? "" : $"opt{flags}");
                    WriteProfile(regions,count,[],directory,mode,winter,flags,null,cache);
                }
            }
        }
        // Bits 0..2 are the connected summer modes. Bit 3 marks a seasonal difference.
        return summerModes | (summerModes!=winterModes ? 8 : 0);
    }
}
