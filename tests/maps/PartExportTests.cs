using System.Diagnostics;
using System.Text;
using System.Text.Json;

namespace Maps;

internal static class PartExportTests
{
    internal static void Run(string engine, string work)
    {
        if (Directory.Exists(work)) throw new InvalidOperationException("Use a new test folder.");
        Directory.CreateDirectory(work);
        string source = Path.Combine(work,"Road.osm.pbf");
        string config = Path.Combine(work,"job.json");
        var points = Enumerable.Range(0,121).Select(i => new OsmPoint(i+1, 53, 50+i/1000d)).ToArray();
        var nodes = points.Select(p => new OsmNode(p.Id,p.Lat,p.Lon,new())).ToArray();
        var ways = Enumerable.Range(0,12).Select(i => new OsmWay(i+1001,points.Skip(i*10).Take(11).ToArray(),
            new() { ["highway"]="residential", ["name"]="Длинная улица" })).ToArray();
        TestPbf.Write(source,nodes,ways,[]);
        // A 5 km test limit exercises exactly the same cut, projection and
        // publication path as the normal WLD1 limit without a regional download.
        string game = Path.Combine(work,"GPS_VEC");
        string links = Path.Combine(game,"links");
        string maps = Path.Combine(game,"maps");
        byte[] original = null;
        for (int pass=1;pass<=2;pass++)
        {
            var request = new {name="Test",inputs=new[]{source},output=work,maxPartKm=5,container=pass==2,volumeMiB=1};
            File.WriteAllText(config, JsonSerializer.Serialize(request));
            var psi = new ProcessStartInfo(engine)
            {
                UseShellExecute=false, CreateNoWindow=true, RedirectStandardOutput=true,
                StandardOutputEncoding=Encoding.UTF8, ArgumentList={"--config",config}
            };
            using var child=Process.Start(psi);
            string log=child.StandardOutput.ReadToEnd();
            child.WaitForExit();
            string stem = pass==1 ? "osm-test" : "osm-test-2";
            string expected=Path.Combine(maps,pass==1 ? stem+"-p01" : stem+".gpsmap");
            if (child.ExitCode!=0 || !log.Contains("PARTS 2 7") || !log.Contains("RESULT "+expected) ||
                (pass==1 && !Directory.Exists(Path.Combine(maps,stem+"-p02"))) ||
                Directory.GetFiles(links,"borders*.bin",SearchOption.AllDirectories).Length!=48)
                throw new InvalidDataException(log);
            if (pass==2) GpsMap.Verify(expected);
            byte[] baseline=File.ReadAllBytes(Path.Combine(links,"borders1.bin"));
            if (original != null && !baseline.SequenceEqual(original))
                throw new InvalidDataException("Replaced previous BDR index");
            original=baseline;
        }
        Console.WriteLine("Two independent sets installed, 48 routing profiles per set.");
    }
}
