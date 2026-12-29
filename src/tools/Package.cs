using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Security.Cryptography;
using System.Text;
using Manifest = System.Collections.Generic.List<(string Name, string Source)>;

namespace GpsTools
{
    internal static class Package
    {
        const string Game = "Vector/GPS_VEC/";
        const string VoicePack = "build/tools/VoicePack.exe";
        const string NavigatorZip = "GPS-PSP-Vector-0.21.zip";
        const string ExporterZip = "GPS-Map-Exporter-Windows.zip";
        static readonly string[] Maps = { "moscow", "ryazan", "mordovia", "penza", "ulyanovsk", "samara", "tolyatti", "syzran" };
        static readonly string[] FeatureUpdates = { "Waypoints", "Transfers", "LastMile" };
        static readonly string[] Targets = new[] { "public", "game", "exporter", "update", "borders", "options", "indexes", "transit", "timetable", "parking" }
            .Concat(FeatureUpdates.Select(feature => feature.ToLowerInvariant())).ToArray();
        internal static string TargetNames => string.Join("|", Targets);
        internal static bool IsTarget(string value) => Targets.Contains(value);

        internal static void Publish(string root, string releasesDirectory, string only)
        {
            if (only != null && !IsTarget(only))
                throw new ArgumentException($"Expected one of {TargetNames}.", nameof(only));
            if (releasesDirectory == null)
                releasesDirectory = Path.Combine(root, "releases", only == "public" ? "v0.21" : "");
            Directory.CreateDirectory(releasesDirectory);
            if (only == "public")
            {
                // Public builds use the same map-free application as the exporter template.
                // Never include local map packs or their checksums in this release.
                Exporter(root, releasesDirectory);
                WriteZip(Path.Combine(releasesDirectory, NavigatorZip), Navigator(root));
                Checksums(releasesDirectory, new[] { ExporterZip, NavigatorZip }
                    .Select(name => Path.Combine(releasesDirectory, name)));
                return;
            }
            if (only == null || only == "game") Release(root, releasesDirectory);
            if (only == null || only == "game" || only == "update") Update(root, releasesDirectory);
            if (only == "borders" || (only == null && File.Exists(Path.Combine(root,"Russia/GPS_VEC/links/borders1.bin"))))
                Borders(root, releasesDirectory);
            if (only == "options" || (only==null && File.Exists(Path.Combine(root,"Russia/GPS_VEC/links/m5/opt1.bin"))))
                Options(root,releasesDirectory);
            if (only == "transit" || (only==null && File.Exists(Path.Combine(root,"Russia/GPS_VEC/links/m5/transit.bin"))))
                Transit(root,releasesDirectory);
            if (only == "timetable" || (only==null && File.Exists(Path.Combine(root,Game,"links/m5/schedule.bin"))))
                Timetable(root,releasesDirectory);
            if (only == "parking" || (only==null && File.Exists(Path.Combine(root,Game,"links/m5/parking.bin"))))
                Parking(root,releasesDirectory);
            foreach (string feature in FeatureUpdates)
            {
                if (only != null && !string.Equals(only, feature, StringComparison.OrdinalIgnoreCase)) continue;
                WriteZip(Path.Combine(releasesDirectory, $"GPS-PSP-Vector-{feature}-0.21.zip"), new Manifest {
                    ("UPDATE.txt", Path.Combine(root, $"docs/UPDATE-{feature}.txt")),
                    ("GPS_VEC/EBOOT.PBP", Path.Combine(root, Game + "EBOOT.PBP")),
                    ("GPS_VEC/languages/en.ini", Path.Combine(root, "assets/en.ini")),
                    ("GPS_VEC/OFL.txt", Path.Combine(root, "assets/OFL.txt"))
                });
            }
            if (only == "indexes") Borders(root,releasesDirectory,true);
            if (only == null || only == "exporter") Exporter(root, releasesDirectory);

            Checksums(releasesDirectory, Directory.GetFiles(releasesDirectory, "GPS-*.zip"));
        }

        static void Checksums(string releasesDirectory, IEnumerable<string> archives)
        {
            var lines = archives.OrderBy(p => p, StringComparer.OrdinalIgnoreCase)
                                .Select(path => BitConverter.ToString(Digest(path)).Replace("-", "").ToLowerInvariant()
                                             + "  " + Path.GetFileName(path) + "\n");
            AtomicWrite(Path.Combine(releasesDirectory, "SHA256SUMS.txt"),
                temp => File.WriteAllText(temp, string.Concat(lines), Encoding.ASCII));
        }

        // Never copy the live game directory wholesale. It can contain private voices and GPS data.
        static Manifest Navigator(string root) => new Manifest
        {
            ("START.txt", Path.Combine(root, "docs/START-Vector.txt")),
            ("docs/RegionalUpdates.md", Path.Combine(root, "docs/RegionalUpdates.md")),
            ("docs/osm-moscow.gpspatch.example", Path.Combine(root, "docs/osm-moscow.gpspatch.example")),
            ("tools/VoicePack.exe", Path.Combine(root, VoicePack)),
            ("GPS_VEC/EBOOT.PBP", Path.Combine(root, Game + "EBOOT.PBP")),
            ("GPS_VEC/OFL.txt", Path.Combine(root, "assets/OFL.txt")),
            ("GPS_VEC/voice_ru.bin", Path.Combine(root, "assets/voice_public.bin")),
            ("GPS_VEC/VOICE-LICENSE.txt", Path.Combine(root, "assets/VOICE-LICENSE.txt")),
            ("GPS_VEC/CC-BY-SA-3.0.txt", Path.Combine(root, "assets/CC-BY-SA-3.0.txt")),
            ("GPS_VEC/voice_en.bin", Path.Combine(root, "assets/voice_en.bin")),
            ("GPS_VEC/languages/en.ini", Path.Combine(root, "assets/en.ini")),
            ("LANGUAGES.txt", Path.Combine(root, "docs/LANGUAGES.txt"))
        };

        static string Labels(string root)
        {
            string atlas = Path.Combine(root, Game + "links/m5/tiles.bin");
            string labels = Path.ChangeExtension(atlas, ".lbl");
            using (var file = new BinaryReader(File.OpenRead(labels)))
            {
                string magic = Encoding.ASCII.GetString(file.ReadBytes(4));
                uint size = file.ReadUInt32(), count = file.ReadUInt32();
                if (magic != "LBL1" || size != new FileInfo(atlas).Length || count == 0)
                    throw new InvalidDataException("Caption file does not match " + atlas);
                file.BaseStream.Position = 12L + count * 8L;
                if (file.ReadUInt32() != uint.MaxValue || file.ReadUInt32() != file.BaseStream.Length)
                    throw new InvalidDataException("Incomplete caption file " + labels);
            }
            return labels;
        }

        static void AddMap(Manifest files, string root, string folder, string name, string magic = null) =>
            AddFile(files, Path.Combine(root, Game), folder, name, magic);

        static void AddFile(Manifest files, string game, string folder, string name, string magic = null)
        {
            string relative = folder + "/" + name;
            string path = Path.Combine(game, relative);
            using (var input = new BinaryReader(File.OpenRead(path)))
            {
                if (input.BaseStream.Length == 0 || input.BaseStream.Length > int.MaxValue)
                    throw new InvalidDataException("Bad size for " + path);
                if (magic != null && Encoding.ASCII.GetString(input.ReadBytes(4)) != magic)
                    throw new InvalidDataException("Bad signature for " + path);
            }
            files.Add(("GPS_VEC/" + relative, path));
        }

        static void ParkingFile(Manifest files,string game,string folder,bool required=false)
        {
            string path=Path.Combine(game,folder,"parking.bin");
            if (!required && !File.Exists(path)) return;
            using (var map=new BinaryReader(File.OpenRead(Path.Combine(game,folder,"map.bin"))))
            using (var index=new BinaryReader(File.OpenRead(path)))
            {
                if (map.BaseStream.Length!=112 || Encoding.ASCII.GetString(map.ReadBytes(4))!="WLD1" ||
                    map.ReadUInt32()!=1 || Encoding.ASCII.GetString(index.ReadBytes(4))!="PRK1" ||
                    index.BaseStream.Length!=32L+12L*index.ReadUInt32() ||
                    !map.ReadBytes(24).SequenceEqual(index.ReadBytes(24)))
                    throw new InvalidDataException("Mismatched parking index: "+path);
                int px=int.MinValue,py=int.MinValue;
                while (index.BaseStream.Position<index.BaseStream.Length)
                {
                    int x=index.ReadInt32(),y=index.ReadInt32();
                    if (index.ReadUInt32()>2 || x< -786432 || x>=786432 || y< -786432 || y>=786432 ||
                        y<py || (y==py && x<=px))
                        throw new InvalidDataException("Invalid parking entry: "+path);
                    px=x; py=y;
                }
            }
            AddFile(files,game,folder,"parking.bin","PRK1");
        }

        static void Parking(string root,string releases)
        {
            string guide=Path.Combine(root,"docs/UPDATE-Parking.txt");
            var files=new Manifest {
                ("UPDATE.txt",guide),
                ("GPS_VEC/EBOOT.PBP",Path.Combine(root,Game,"EBOOT.PBP")),
                ("GPS_VEC/languages/en.ini",Path.Combine(root,"assets/en.ini")),
                ("GPS_VEC/OFL.txt",Path.Combine(root,"assets/OFL.txt"))
            };
            ParkingFile(files,Path.Combine(root,Game),"links/m5",true);
            var extra=new Manifest { ("UPDATE.txt",guide) };
            string game=Path.Combine(root,"International/GPS_VEC");
            if (Directory.Exists(Path.Combine(game,"maps")))
                foreach (string dir in Directory.GetDirectories(Path.Combine(game,"maps"),"osm-*")
                                                .OrderBy(x=>x,StringComparer.Ordinal))
                    if (File.Exists(Path.Combine(dir,"map.bin")))
                        ParkingFile(extra,game,"maps/"+Path.GetFileName(dir));
            WriteZip(Path.Combine(releases,"GPS-PSP-Vector-Parking-0.21.zip"),files);
            if (extra.Count>1)
                WriteZip(Path.Combine(releases,"GPS-PSP-Regional-Parking-0.21.zip"),extra);
        }

        // Only include overrides declared by the exporter. Stale files from
        // earlier updates or personal data must not leak into a distribution.
        static void SeasonalFiles(Manifest files, string game, string folder)
        {
            string path=Path.Combine(game,folder,"seasons.bin");
            if (!File.Exists(path)) return;
            AddFile(files,game,folder,"seasons.bin","SEAS");
            using (var meta=new BinaryReader(File.OpenRead(path)))
            {
                if (meta.BaseStream.Length!=28) throw new InvalidDataException("Invalid SEAS "+path);
                meta.BaseStream.Position=4;
                for (int i=0;i<6;i++)
                {
                    int length=meta.ReadInt32();
                    string name="roads"+(1<<(i%3))+".bin";
                    string dir=folder;
                    if (i>=3)
                    {
                        if (length==0) continue;
                        dir+="/winter";
                        AddFile(files,game,dir,name,"MCZ2");
                    }
                    if (length<32 || new FileInfo(Path.Combine(game,dir,name)).Length!=length)
                        throw new InvalidDataException("Inconsistent seasonal roads "+path);
                }
            }
        }

        // OPT is keyed to the exact MCZ2 layout and the selected season.
        static void ProfileFiles(Manifest files,string game,string folder,bool required=false)
        {
            if (!required && !File.Exists(Path.Combine(game,folder,"opt1.bin"))) return;
            foreach (string dir in new[]{folder,folder+"/winter"})
            foreach (int mode in new[]{1,2,4})
            {
                string road=Path.Combine(game,dir,$"roads{mode}.bin");
                if (dir!=folder && !File.Exists(road)) continue;
                AddFile(files,game,dir,$"opt{mode}.bin","OPT1");
                using(var input=new BinaryReader(File.OpenRead(road)))
                using(var opt=new BinaryReader(File.OpenRead(files.Last().Source)))
                {
                    opt.BaseStream.Position=4;
                    if (Encoding.ASCII.GetString(input.ReadBytes(4))!="MCZ2"||input.ReadInt32()!=1||
                        input.ReadInt32()!=mode || opt.ReadInt32()!=1 || opt.ReadInt32()!=mode)
                        throw new InvalidDataException("Mismatched profile: "+road);
                    input.ReadInt32();
                    int begin=input.ReadInt32(),bytes=input.ReadInt32();
                    if(opt.ReadInt32()!=bytes || opt.ReadInt32()!=input.BaseStream.Length ||
                       opt.ReadInt32()!=begin || opt.ReadInt32()!=opt.BaseStream.Length ||
                       opt.ReadInt32()!=(bytes-begin+4095)/4096)
                        throw new InvalidDataException("Incompatible options: "+road);
                }
            }
            if (File.Exists(Path.Combine(game,folder,"transit.bin")))
                AddFile(files,game,folder,"transit.bin","TRN1");
            if (folder=="links/m5") ScheduleFiles(files,game);
        }

        static void ScheduleFiles(Manifest files,string game,bool required=false)
        {
            if (!required && !File.Exists(Path.Combine(game,"links/m5/schedule.bin"))) return;
            AddFile(files,game,"links/m5","schedule.bin","SCH1");
            AddFile(files,game,"links/m5","scheduled.bin","TRN1");
            AddFile(files,game,"links/m5","SCHEDULE-SOURCES.txt");
        }

        static void Timetable(string root,string releases)
        {
            var files=new Manifest {
                ("UPDATE.txt",Path.Combine(root,"docs/UPDATE-Timetable.txt")),
                ("GPS_VEC/EBOOT.PBP",Path.Combine(root,Game+"EBOOT.PBP")),
                ("GPS_VEC/languages/en.ini",Path.Combine(root,"assets/en.ini"))
            };
            ScheduleFiles(files,Path.Combine(root,Game),true);
            WriteZip(Path.Combine(releases,"GPS-PSP-Vector-Timetable-0.21.zip"),files);
        }

        // The small transit update is independent of the seasonal CH and BDR files.
        static void Transit(string root,string releases)
        {
            string game=Path.Combine(root,"Russia/GPS_VEC");
            var files=new Manifest {
                ("UPDATE.txt",Path.Combine(root,"docs/UPDATE-Transit.txt")),
                ("GPS_VEC/EBOOT.PBP",Path.Combine(root,Game+"EBOOT.PBP")),
                ("GPS_VEC/languages/en.ini",Path.Combine(root,"assets/en.ini"))
            };
            AddFile(files,game,"links/m5","transit.bin","TRN1");
            ScheduleFiles(files,game);
            foreach(string dir in Directory.GetDirectories(Path.Combine(game,"maps"),"osm-*").OrderBy(p=>p,StringComparer.Ordinal))
            {
                if (File.Exists(Path.Combine(dir,"transit.bin")))
                    AddFile(files,game,"maps/"+Path.GetFileName(dir),"transit.bin","TRN1");
            }
            WriteZip(Path.Combine(releases,"GPS-PSP-Vector-Transit-0.21.zip"),files);
        }

        static void Options(string root,string releases)
        {
            string game=Path.Combine(root,"Russia/GPS_VEC");
            var files=new Manifest {
                ("UPDATE.txt",Path.Combine(root,"docs/UPDATE-Options.txt")),
                ("GPS_VEC/EBOOT.PBP",Path.Combine(root,Game+"EBOOT.PBP")),
                ("GPS_VEC/languages/en.ini",Path.Combine(root,"assets/en.ini"))
            };
            ProfileFiles(files,game,"links/m5",true);
            foreach(string dir in Directory.GetDirectories(Path.Combine(game,"maps"),"osm-*").OrderBy(p=>p,StringComparer.Ordinal))
                ProfileFiles(files,game,"maps/"+Path.GetFileName(dir),true);
            WriteZip(Path.Combine(releases,"GPS-PSP-Vector-Routes-0.21.zip"),files);
        }

        // A region may consist of several independent WLD1 maps. The ZIP is an
        // add-on: no EBOOT, saved locations or other files from the installation.
        internal static void Region(string root, string output, string[] ids)
        {
            var files = new Manifest();
            string game = Path.Combine(root, "GPS_VEC");
            var seen = new HashSet<string>();
            foreach (string id in ids)
            {
                if (!System.Text.RegularExpressions.Regex.IsMatch(id, @"\Aosm-[a-z0-9-]+\z") || !seen.Add(id))
                    throw new ArgumentException("Expected unique osm- map IDs.");
                string folder = "maps/" + id;
                AddFile(files, game, folder, "name.txt");
                AddFile(files, game, folder, "MAP-LICENSE.txt");
                AddFile(files, game, folder, "map.bin", "WLD1");
                AddFile(files, game, folder, "addresses.bin", "ADR2");
                AddFile(files, game, folder, "tiles.bin", "VTA2");
                AddFile(files, game, folder, "tiles.lbl", "LBL1");
                AddFile(files, game, folder, "tiles.nam", "NAM1");
                if (File.Exists(Path.Combine(game,folder,"tiles.trk")))
                    AddFile(files, game, folder, "tiles.trk", "TRK1");
                foreach (string road in new[] { "roads1.bin", "roads2.bin", "roads4.bin" })
                    AddFile(files, game, folder, road, "MCZ2");
                SeasonalFiles(files,game,folder);
                ProfileFiles(files,game,folder);
                ParkingFile(files,game,folder);
            }
            WriteZip(output, files);
        }

        static void Release(string root, string releases)
        {
            var files = Navigator(root);
            AddMap(files, root, "links/m5", "map.bin", "WLD1");
            AddMap(files, root, "links/m5", "tiles.bin", "VTA2");
            AddMap(files, root, "links/m5", "tiles.nam", "NAM1");
            if (File.Exists(Path.Combine(root,Game,"links/m5/tiles.trk")))
                AddMap(files, root, "links/m5", "tiles.trk", "TRK1");
            foreach (string road in new[] { "roads1.bin", "roads2.bin", "roads4.bin" })
                AddMap(files, root, "links/m5", road, "MCZ2");
            SeasonalFiles(files,Path.Combine(root,Game),"links/m5");
            ProfileFiles(files,Path.Combine(root,Game),"links/m5");
            ParkingFile(files,Path.Combine(root,Game),"links/m5");
            AddMap(files, root, "links/m5", "MAP-LICENSE.txt");
            files.Add(("GPS_VEC/links/m5/tiles.lbl", Labels(root)));
            foreach (string slug in Maps)
            {
                string folder = "maps/" + slug;
                AddMap(files, root, folder, "map.bin", "WLD1");
                AddMap(files, root, folder, "name.txt");
                AddMap(files, root, folder, "addresses.bin", "ADR2");
                AddMap(files, root, folder, "area.bin", "POL1");
                AddMap(files, root, folder, "MAP-LICENSE.txt");
            }
            WriteZip(Path.Combine(releases, NavigatorZip), files);
            Console.WriteLine("Installed bytes: " + files.Where(f => f.Name.StartsWith("GPS_VEC/", StringComparison.Ordinal))
                                                       .Sum(f => new FileInfo(f.Source).Length));
            // The Moscow address file uses the shared M5 grid. Keep it out
            // of the generic update, which can be used with custom maps.
            var moscow = new Manifest {
                ("GPS_VEC/EBOOT.PBP", Path.Combine(root, Game + "EBOOT.PBP")),
                ("UPDATE.txt", Path.Combine(root, "docs/UPDATE-Moscow.txt")),
                ("MAP-LICENSE.txt", Path.Combine(root, Game + "maps/moscow/MAP-LICENSE.txt"))
            };
            AddMap(moscow, root, "maps/moscow", "addresses.bin", "ADR2");
            WriteZip(Path.Combine(releases, "GPS-PSP-Vector-Moscow-0.21.zip"), moscow);
            var addresses = new Manifest {
                ("GPS_VEC/EBOOT.PBP", Path.Combine(root, Game + "EBOOT.PBP")),
                ("UPDATE.txt", Path.Combine(root, "docs/UPDATE-Addresses.txt")),
                ("MAP-LICENSE.txt", Path.Combine(root, Game + "links/m5/MAP-LICENSE.txt"))
            };
            foreach (string slug in Maps)
                AddMap(addresses, root, "maps/" + slug, "addresses.bin", "ADR2");
            WriteZip(Path.Combine(releases, "GPS-PSP-Vector-Addresses-0.21.zip"), addresses);
        }

        static void Borders(string root, string releases,bool onlyIndexes=false)
        {
            string game = Path.Combine(root, "Russia/GPS_VEC");
            var files = new Manifest {
                ("UPDATE.txt", Path.Combine(root, "docs/UPDATE-Borders.txt")),
                ("GPS_VEC/EBOOT.PBP", Path.Combine(root, Game + "EBOOT.PBP"))
            };
            bool seasons=Directory.Exists(Path.Combine(game,"links/winter"));
            files.Add(("GPS_VEC/languages/en.ini",Path.Combine(root,"assets/en.ini")));
            foreach (string dir in seasons ? new[]{"links","links/winter"} : new[]{"links"})
            foreach (int mode in new[] {1,2,4})
            {
                AddFile(files, game, dir, $"borders{mode}.bin");
                using (var f = new BinaryReader(File.OpenRead(files.Last().Source)))
                {
                    string magic=Encoding.ASCII.GetString(f.ReadBytes(4));
                    if ((magic!="BDR1" && magic!="BDR2") || f.ReadInt32() != mode || f.ReadUInt32() > 128 ||
                        f.ReadUInt32() > 16384 || f.ReadUInt32() != f.BaseStream.Length)
                        throw new InvalidDataException("Invalid border index for mode " + mode);
                    f.BaseStream.Position=24+92;
                    if (f.ReadInt32()!=(dir=="links" ? 0 : 1))
                        throw new InvalidDataException("Inconsistent border season for "+dir);
                }
            }
            if (onlyIndexes || File.Exists(Path.Combine(game,"links/opt1/borders1.bin")))
            {
                foreach(string season in new[]{"links","links/winter"})
                for (int mask=1;mask<=7;mask++)
                foreach(int mode in new[]{1,2,4})
                {
                    AddFile(files,game,season+"/opt"+mask,$"borders{mode}.bin");
                    using(var r=new BinaryReader(File.OpenRead(files.Last().Source)))
                    {
                        string magic=Encoding.ASCII.GetString(r.ReadBytes(4));
                        if ((magic!="BDR1" && magic!="BDR2") || r.ReadInt32()!=mode ||
                            r.ReadUInt32()>128 || r.ReadUInt32()>16384 || r.ReadUInt32()!=r.BaseStream.Length)
                            throw new InvalidDataException("Invalid route index: "+files.Last().Name);
                        r.BaseStream.Position=24+92;
                        if(r.ReadInt32()!=(2*mask+(season=="links"?0:1)))
                            throw new InvalidDataException("Incorrect options: "+files.Last().Name);
                    }
                }
            }
            AddFile(files, game, "links", "BORDERS-LICENSE.txt");
            WriteZip(Path.Combine(releases, "GPS-PSP-Vector-Borders-0.21.zip"), files);
            if (onlyIndexes) return;
            files.RemoveAll(f=>f.Name.StartsWith("GPS_VEC/links/opt",StringComparison.Ordinal) ||
                               f.Name.StartsWith("GPS_VEC/links/winter/opt",StringComparison.Ordinal));
            if (seasons)
            {
                // A cumulative road-only update for the old Russia packs.
                // All entries can be extracted individually on a FAT32 card.
                files[0]=("UPDATE.txt",Path.Combine(root,"docs/UPDATE-Seasons.txt"));
                string[] folders=Directory.GetDirectories(Path.Combine(game,"maps"),"osm-*")
                    .Select(p=>"maps/"+Path.GetFileName(p))
                    .Where(p=>File.Exists(Path.Combine(game,p,"seasons.bin")) || p=="maps/osm-krym")
                    .OrderBy(p=>p,StringComparer.Ordinal).ToArray();
                foreach (string folder in new[]{"links/m5"}.Concat(folders))
                {
                    foreach (int mode in new[]{1,2,4})
                        AddFile(files,game,folder,$"roads{mode}.bin","MCZ2");
                    SeasonalFiles(files,game,folder);
                }
                WriteZip(Path.Combine(releases,"GPS-PSP-Vector-Seasons-0.21.zip"),files);
                return;
            }
            // Existing regional packs need their updated MCZ2 offsets too.
            // Keep the smaller Borders ZIP for new, selective installations.
            if (File.Exists(Path.Combine(root,"docs/UPDATE-Ferries.txt")))
            {
                files[0]=("UPDATE.txt", Path.Combine(root,"docs/UPDATE-Ferries.txt"));
                foreach (string area in new[]{"osm-yakutiya-yug","osm-yakutiya-vostok",
                                              "osm-magadanskaya-oblast","osm-chukotka-zapad","osm-krym",
                                              "osm-yakutiya-severo-zapad","osm-yakutiya-severo-vostok",
                                              "osm-yakutiya-yugo-zapad","osm-chukotka-vostok"})
                    foreach (int mode in new[]{1,2,4})
                        AddFile(files,game,"maps/"+area,$"roads{mode}.bin","MCZ2");
                WriteZip(Path.Combine(releases,"GPS-PSP-Vector-Ferries-0.21.zip"),files);
            }
        }

        static void Update(string root, string releases)
        {
            // The minimal patch keeps the user's maps, translations, voices and saved data intact.
            var patch = new Manifest { ("GPS_VEC/EBOOT.PBP", Path.Combine(root, Game + "EBOOT.PBP")) };
            var files = new Manifest(patch);
            AddMap(files, root, "links/m5", "tiles.nam", "NAM1");
            files.Add(("GPS_VEC/links/m5/tiles.lbl", Labels(root)));
            files.Add(("GPS_VEC/voice_en.bin", Path.Combine(root, "assets/voice_en.bin")));
            files.Add(("GPS_VEC/languages/en.ini", Path.Combine(root, "assets/en.ini")));
            files.Add(("tools/VoicePack.exe", Path.Combine(root, VoicePack)));
            files.Add(("LANGUAGES.txt", Path.Combine(root, "docs/LANGUAGES.txt")));
            files.Add(("UPDATE.txt", Path.Combine(root, "docs/UPDATE-Vector.txt")));
            WriteZip(Path.Combine(releases, "GPS-PSP-Vector-Update.zip"), files);
            WriteZip(Path.Combine(releases, "GPS-PSP-Vector-0.20-to-0.21.zip"), patch);
        }

        static IEnumerable<string> EngineFiles(string folder)
        {
            if ((File.GetAttributes(folder) & FileAttributes.ReparsePoint) != 0)
                throw new InvalidDataException("Unexpected directory link " + folder);
            foreach (string path in Directory.EnumerateFiles(folder))
            {
                string name = Path.GetFileName(path).ToLowerInvariant();
                string ext = Path.GetExtension(name);
                if ((File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0 ||
                    name == "eboot.pbp" || name == "places.bin" || name == "settings.ini" ||
                    name == "gps_last.bin" || name == "gps_init_data.bin" ||
                    (name.StartsWith("voice_", StringComparison.Ordinal) && ext == ".bin") ||
                    ext == ".pbf" || ext == ".log" || ext == ".tmp" || ext == ".py" || ext == ".pyd" || ext == ".pyc")
                    throw new InvalidDataException("Unexpected file " + path);
                yield return path;
            }
            foreach (string child in Directory.EnumerateDirectories(folder))
                foreach (string path in EngineFiles(child))
                    yield return path;
        }

        static void Exporter(string root, string releases)
        {
            string exporter = Path.Combine(root, "Exporter");
            var files = new Manifest
            {
                ("Exporter/MapExporter.exe", Path.Combine(exporter, "MapExporter.exe")),
                ("Exporter/README.txt", Path.Combine(exporter, "README.txt")),
                ("Exporter/docs/RegionalUpdates.md", Path.Combine(root, "docs/RegionalUpdates.md")),
                ("Exporter/docs/osm-moscow.gpspatch.example", Path.Combine(root, "docs/osm-moscow.gpspatch.example")),
                ("Exporter/LANGUAGES.txt", Path.Combine(root, "docs/LANGUAGES.txt")),
                ("Exporter/languages/en.ini", Path.Combine(exporter, "languages/en.ini")),
                ("Exporter/tools/VoicePack.exe", Path.Combine(root, VoicePack)),
                ("Exporter/engine/map_export.exe", Path.Combine(exporter, "engine/map_export.exe"))
            };
            foreach (var item in Navigator(root).Where(f => f.Name.StartsWith("GPS_VEC/", StringComparison.Ordinal)))
            {
                string template = Path.Combine(exporter, "template", item.Name);
                if (!Digest(item.Source).SequenceEqual(Digest(template)))
                    throw new InvalidDataException("Outdated or private template: " + template);
                files.Add(("Exporter/template/" + item.Name, item.Source));
            }
            if (Directory.Exists(Path.Combine(exporter, "engine", "_internal")))
                throw new InvalidDataException("Rebuild the C# map exporter before packaging.");
            foreach (string name in new[] { "native", "licenses" })
            {
                string folder = Path.Combine(exporter, "engine", name);
                foreach (string path in EngineFiles(folder).OrderBy(p => p, StringComparer.OrdinalIgnoreCase))
                    files.Add(("Exporter/" + path.Substring(exporter.Length + 1).Replace('\\', '/'), path));
            }
            foreach (string exe in new[] { "region_ch", "road_options", "vector_tiles", "pack_roads", "export_check" })
                if (!files.Any(f => f.Name == "Exporter/engine/native/" + exe + ".exe"))
                    throw new FileNotFoundException("Missing " + exe);
            WriteZip(Path.Combine(releases, ExporterZip), files);
        }

        static byte[] Digest(string path)
        {
            using (var source = File.OpenRead(path))
            using (var hash = new SHA256Cng())
                return hash.ComputeHash(source);
        }

        static void AtomicWrite(string path, Action<string> write)
        {
            string temp = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
            try
            {
                write(temp);
                if (File.Exists(path)) File.Replace(temp, path, null);
                else File.Move(temp, path);
            }
            finally { File.Delete(temp); }
        }

        static void WriteZip(string path, Manifest files)
        {
            long[] sizes = files.Select(f => new FileInfo(f.Source).Length).ToArray();
            AtomicWrite(path, temp =>
            {
                using (var zip = new ZipArchive(File.Create(temp), ZipArchiveMode.Create))
                {
                    for (int i = 0; i < files.Count; i++)
                    {
                        var item = files[i];
                        Console.WriteLine("{0} {1}", item.Name, sizes[i]);
                        // Road graphs and the atlas already contain zlib-compressed blocks.
                        bool packed = item.Name.EndsWith("/tiles.bin", StringComparison.Ordinal)
                                   || Path.GetFileName(item.Name).StartsWith("opt", StringComparison.Ordinal)
                                   || Path.GetFileName(item.Name).StartsWith("roads", StringComparison.Ordinal);
                        var entry = zip.CreateEntry(item.Name, packed ? CompressionLevel.NoCompression : CompressionLevel.Fastest);
                        DateTime modified = File.GetLastWriteTime(item.Source);
                        if (modified.Year >= 1980 && modified.Year <= 2107) entry.LastWriteTime = modified;
                        using (Stream contents = entry.Open())
                        using (var source = File.OpenRead(item.Source))
                            source.CopyTo(contents);
                    }
                }
                // Framework 4.8 doesn't expose entry CRCs. Verify every decompressed stream against its source.
                using (var zip = new ZipArchive(File.OpenRead(temp), ZipArchiveMode.Read))
                using (var hash = new SHA256Cng())
                {
                    if (zip.Entries.Count != files.Count) throw new InvalidDataException("Unexpected entries in " + path);
                    for (int i = 0; i < files.Count; i++)
                    {
                        var entry = zip.Entries[i];
                        if (entry.FullName != files[i].Name || entry.Length != sizes[i])
                            throw new InvalidDataException("Unexpected package entry: " + entry.FullName);
                        using (Stream contents = entry.Open())
                            if (!hash.ComputeHash(contents).SequenceEqual(Digest(files[i].Source)))
                                throw new InvalidDataException("Incorrect package file: " + entry.FullName);
                    }
                }
            });
            Console.WriteLine("{0} {1} bytes, verified", Path.GetFileName(path), new FileInfo(path).Length);
        }
    }
}
