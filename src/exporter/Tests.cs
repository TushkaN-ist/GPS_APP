using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using System.Web.Script.Serialization;
using System.Windows.Forms;

namespace Exporter
{
    internal static class Tests
    {
        internal static void WaitForUi(Task task)
        {
            while (!task.IsCompleted)
            {
                Application.DoEvents();
                System.Threading.Thread.Sleep(10);
            }
            task.GetAwaiter().GetResult();
            Application.DoEvents();
        }

        private static void Catalog(string dir, string suffix)
        {
            using (var picker = new RegionPicker(Path.Combine(dir, "catalog-test")))
            {
                if (picker.Rows.Items.Count < 88 || MapRegion.All.Any(r => r.Estimate <= 0 ||
                    !r.Source.AbsoluteUri.EndsWith(".osm.pbf") || r.Source.Scheme != "https" ||
                    r.Name.Length == 0 || System.Text.Encoding.UTF8.GetByteCount(r.Name) > 95))
                    throw new Exception("Invalid download catalog");
                Capture(picker, Path.Combine(dir, "regions" + suffix));
                picker.Query.Text = "ТоЛьЯтТи";
                if (picker.Rows.Items.Count != 1 || ((MapRegion)picker.Rows.Items[0]).Id != "samara_oblast")
                    throw new Exception("Tolyatti not found");
                picker.Rows.SetSelected(0, true);
                picker.Query.Text = "Ивантеевка";
                if (picker.Rows.Items.Count != 1 || ((MapRegion)picker.Rows.Items[0]).Id != "moscow_oblast")
                    throw new Exception("Ivanteevka not found");
                picker.Rows.SetSelected(0, true);
                picker.Query.Text = "Moscow";
                string central = MapRegion.All.Single(r => r.Id == "moscow").Area;
                picker.AreaMenu.Items.Cast<ToolStripMenuItem>().Single(i => i.Text == central).PerformClick();
                if (picker.Rows.Items.Count != 2 || picker.Chosen != 2 || picker.Rows.SelectedItems.Count != 1)
                    throw new Exception("Filtering lost the selection");
                picker.Rows.SetSelected(0, true);
                picker.OnlySelected.Checked = true;
                if (picker.Rows.Items.Count != 3 || picker.Rows.SelectedItems.Count != 3)
                    throw new Exception("Hidden selections");
                picker.Rows.SetSelected(0, false);
                Application.DoEvents();
                if (picker.Chosen != 2 || picker.Rows.Items.Count != 2) throw new Exception("Removal");
                picker.OnlySelected.Checked = false;
                picker.Query.Text = "";
                picker.Rows.TopIndex = Math.Max(0, picker.Rows.SelectedIndices[0] - 3);
                Capture(picker, Path.Combine(dir, "regions-selected" + suffix));
                picker.Query.Text = "no matching area";
                if (picker.Rows.Items.Count != 0 || picker.Chosen != 2) throw new Exception("Empty region filter");
            }
        }

        // Explicit opt-in. The normal build and test commands make no network requests.
        private static void LiveDownload(string directory, string[] ids)
        {
            using (var client = new RegionDownload())
            using (var picker = new RegionPicker(directory))
            using (var window = new Window(Array.Empty<string>()))
            {
                var handle = picker.Handle;
                foreach (string id in ids)
                {
                    var item = MapRegion.All.Single(r => r.Id == id);
                    picker.Rows.SetSelected(picker.Rows.Items.IndexOf(item), true);
                }
                WaitForUi(picker.DownloadAsync(client));
                if (picker.Files.Length != ids.Length)
                {
                    Capture(picker, Path.Combine(directory, "error"));
                    throw new Exception("Download failed. See error.png");
                }
                window.AddFiles(picker.Files);
                window.RegionName.Text = "Test";
                window.AddFiles(picker.Files);
                if (window.Settings.Files.Count != ids.Length || window.RegionName.Text != "Test")
                    throw new Exception("Sources were not merged correctly");
                foreach (string file in picker.Files) Console.WriteLine(file + " " + new FileInfo(file).Length);
                Capture(picker, Path.Combine(directory, "downloaded"));
            }
        }

        // Hide the window throughout the test. Draw the client area and controls via WM_PRINT.
        private static void Capture(Form window, string path)
        {
            window.CreateControl();
            var hwnd = window.Handle;
            foreach (Control c in window.Controls) { c.CreateControl(); hwnd = c.Handle; }
            using (var bitmap = new Bitmap(window.Width, window.Height))
            {
                window.DrawToBitmap(bitmap, new Rectangle(0, 0, bitmap.Width, bitmap.Height));
                bitmap.Save(path + ".png", ImageFormat.Png);
            }
        }

        private static void MapFormat(string dir, string suffix)
        {
            string scratch = Directory.CreateDirectory(Path.Combine(dir, "format-test")).FullName;
            string source = Path.Combine(scratch, "region.osm.pbf");
            string first = Path.Combine(scratch, "region.gpsmap");
            string second = first + ".002";
            foreach (string file in new[] { source, first, second }) File.WriteAllText(file, "fixture");
            if (!Engine.Installed(first) || !Engine.Installed(scratch) || Engine.Installed(second) ||
                Engine.Installed(source) || Engine.Installed(null)) throw new Exception("Invalid map RESULT detection");
            var settings = new Settings { Name = "Region", Output = scratch };
            settings.Files.Add(source);
            void CheckJson(bool package, int mib)
            {
                var json = new JavaScriptSerializer().Deserialize<Dictionary<string, object>>(settings.Json());
                if (!Equals(json["container"], package) || !Equals(json["volumeMiB"], mib))
                    throw new Exception("Incorrect export format or volume size");
            }
            CheckJson(true, 1900);
            using (var dialog = new Positions(settings))
            {
                Capture(dialog, Path.Combine(dir, "coords" + suffix));
                if (!dialog.Package.Checked || dialog.Folders.Checked || !dialog.Volume.Enabled || dialog.Volume.Text != "1900")
                    throw new Exception("Expected .gpsmap by default");
                foreach (string invalid in new[] { "", "0", "2048", "-1", "1.5", "x", "999999999999" })
                {
                    dialog.Volume.Text = invalid;
                    dialog.Apply();
                    if (dialog.DialogResult == DialogResult.OK) throw new Exception("Accepted invalid volume size");
                    CheckJson(true, 1900);
                }
                Capture(dialog, Path.Combine(dir, "invalid-size" + suffix));
                dialog.Folders.Checked = true;
                if (dialog.Volume.Enabled || dialog.Package.Checked) throw new Exception("Volume limit in folder mode");
                dialog.Apply();
                if (dialog.DialogResult != DialogResult.OK) throw new Exception("Folder mode blocked by inactive field");
                CheckJson(false, 1900);
            }
            foreach (int limit in new[] { 1, 2047, 1024 })
            {
                using (var dialog = new Positions(settings))
                {
                    if (dialog.Folders.Checked == settings.Container || dialog.Volume.Enabled != settings.Container ||
                        dialog.Volume.Text != settings.VolumeMiB.ToString()) throw new Exception("Lost map settings");
                    dialog.Package.Checked = true;
                    if (!dialog.Volume.Enabled || dialog.Folders.Checked) throw new Exception("Volume field disabled");
                    dialog.Volume.Text = limit.ToString();
                    dialog.Apply();
                    if (dialog.DialogResult != DialogResult.OK) throw new Exception("Valid volume size rejected");
                    CheckJson(true, limit);
                }
            }
            using (var dialog = new Positions(settings))
            {
                dialog.Folders.Checked = true;
                dialog.Close();
                CheckJson(true, 1024);
            }
            settings.VolumeMiB = 2048;
            if (settings.Validate() != Languages.T("E_VOLUME")) throw new Exception("Missing volume validation");
        }

        private static int Export(string home, string input, string dest, string mode)
        {
            using (var window = new Window(new[] { input }, home))
            {
                window.Destination.Text = dest;
                if (window.RegionName.Text == "Monaco") window.RegionName.Text = "Монако";
                window.CreateControl();
                var hwnd = window.Handle;
                var export = window.Export();
                bool captured = false;
                while (!export.IsCompleted)
                {
                    Application.DoEvents();
                    if (mode == "cancel" && window.Percent >= 2) window.Stop();
                    if (!captured && window.Percent >= 70 && window.Percent < 95)
                    {
                        Capture(window, Path.Combine(AppDomain.CurrentDomain.BaseDirectory, "running"));
                        captured = true;
                    }
                    System.Threading.Thread.Sleep(40);
                }
                export.GetAwaiter().GetResult();
                Console.WriteLine(window.Transcript);
                string image = mode == "cancel" ? "cancelled" : window.Complete ? "finished" : "failed";
                Capture(window, Path.Combine(AppDomain.CurrentDomain.BaseDirectory, image));
                if (mode == "cancel") return !window.Complete && window.Transcript.Contains("CANCELLED") ? 0 : 1;
                if (mode == "fail") return !window.Complete && window.Transcript.Contains("ERROR") ? 0 : 1;
                return window.Complete && window.Percent == 100 ? 0 : 1;
            }
        }

        [STAThread]
        static int Main(string[] args)
        {
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);
            string scratch = Path.Combine(AppDomain.CurrentDomain.BaseDirectory, "test-languages");
            string preference = Path.Combine(scratch, "choice.txt");
            string packs = Path.Combine(scratch, "languages");
            Directory.CreateDirectory(packs);
            File.WriteAllText(preference, "unknown");
            Languages.Initialize(scratch, preference);
            if (Languages.Current != "ru") return 5;

            if (args[0] == "download" && args.Length > 2)
            {
                LiveDownload(Directory.CreateDirectory(args[1]).FullName, args.Skip(2).ToArray());
                return 0;
            }

            if (args[0] == "export" || args[0] == "cancel" || args[0] == "fail")
            {
                Languages.Use("en");
                return Export(args[1], args[2], args[3], args[0]);
            }
            string dir = args[1];
            DownloadTests.Run(dir);
            Catalog(dir, "");
            MapFormat(dir, "");
            if (!Settings.Coordinate("53,507", true, out double d) || Math.Abs(d - 53.507) > 0.0001 ||
               Settings.Coordinate("90", true, out d) || Settings.Coordinate("NaN", false, out d)) return 1;
            if (!Engine.ProgressLine("PROGRESS 71 Построение карты", out int percent, out string msg) || percent != 71 || msg != "Построение карты") return 2;
            if (Engine.ProgressLine("PROGRESS 101 Ошибка", out percent, out msg)) return 3;
            string samples = Path.Combine("data", "osm");
            string[] files = Directory.Exists(samples) ? Directory.GetFiles(samples, "moscow*.osm.pbf").Take(4).ToArray() : new string[0];
            using (var window = new Window(new string[0]))
            {
                window.Destination.Text = @"D:\Карты PSP";
                Capture(window, Path.Combine(dir, "main"));
                window.AddFiles(files);
                window.AddFiles(files);
                if (window.Settings.Files.Count != files.Length) return 4;
                window.RegionName.Text = "Москва и Московская область";
                Capture(window, Path.Combine(dir, "selected"));
            }
            using (var dialog = new Guide()) Capture(dialog, Path.Combine(dir, "help"));
            using (var window = new Window(files))
            {
                window.RegionName.Text = "Тольятти";
                window.Destination.Text = @"D:\Data";
                window.LanguageMenu.Items["en"].PerformClick();
                if (window.Text != "PSP Map Exporter" || window.RegionName.Text != "Тольятти" ||
                    window.Destination.Text != @"D:\Data" || window.Settings.Files.Count != files.Length) return 6;
                window.OnLine("PROGRESS 82 Масштаб 11 · 3 из 8 блоков");
                if (!window.Transcript.Contains("Zoom 11 · 3 of 8 blocks")) return 7;
                window.LanguageMenu.Items["ru"].PerformClick();
                if (window.Text != "Экспорт карт для PSP") return 8;
                window.LanguageMenu.Items["en"].PerformClick();
                using (var log = new LogWindow(window.Transcript)) Capture(log, Path.Combine(dir, "log-en"));
            }
            File.WriteAllText(Path.Combine(packs, "fr.ini"),
                "NAME=Français\nAPP_TITLE=Cartes pour PSP\nHELP=Aide\nLOG_SOURCE=Fichier\nDEFAULT_FOLDER=..\\bad\n", System.Text.Encoding.UTF8);
            File.WriteAllBytes(Path.Combine(packs, "bad.ini"), new byte[] { 0xff, 0xfd });
            File.WriteAllText(Path.Combine(packs, "missing.ini"), "HELP=Test");
            Languages.Initialize(scratch, preference);
            if (Languages.Current != "en" || !Languages.Codes.Contains("fr") ||
                Languages.Codes.Contains("bad") || Languages.Codes.Contains("missing")) return 9;
            Catalog(dir, "-en");
            MapFormat(dir, "-en");
            if (Languages.Worker("Недостаточно места в папке установки.") != "Insufficient space in the installation folder." ||
                Languages.Worker("Платные участки и покрытие дорог") != "Reading tolls and road surfaces" ||
                Languages.Worker("Маршруты общественного транспорта") != "Reading public transport routes" ||
                Languages.Worker("Парковки и подъезды") != "Reading car parks and entrances" ||
                Languages.Worker("Упаковка .gpsmap · 2/4") != "Packaging .gpsmap · 2/4" ||
                Languages.Worker("Проверьте размер тома. Допустимо от 1 до 2047 МиБ.") !=
                    "Check the volume size. Enter a value from 1 to 2047 MiB." ||
                Languages.Worker("Варианты маршрута · пешком") != "Routing options · walking" ||
                Languages.Worker("Не удалось подготовить варианты маршрута (road_options, код 1).") !=
                    "Could not prepare routing options (road_options, code 1)." ||
                Languages.Worker("Границы 1/2 · Район.osm.pbf") != "Checking boundaries 1/2 · Район.osm.pbf" ||
                Languages.Worker("Часть 1/2 · Масштаб 11 · 3 из 8 блоков") != "Part 1/2 · Zoom 11 · 3 of 8 blocks" ||
                Languages.Worker("Нет общих узлов · пешком · лето") != "No shared nodes · walking · summer" ||
                Languages.Worker("Не удалось прочитать A.osm.pbf. Неверный заголовок OSM PBF.") !=
                    "Could not read A.osm.pbf. Invalid OSM PBF header." ||
                Languages.Worker("Не удалось прочитать A.osm.pbf. Неподдерживаемое расширение OSM PBF: Example") !=
                    "Could not read A.osm.pbf. Unsupported OSM PBF feature: Example" ||
                Languages.Worker("Не удалось прочитать A.osm.pbf. В файле нет границ или дорог с координатами.") !=
                    "Could not read A.osm.pbf. The file has no boundaries or roads with coordinates.") return 10;
            using (var window = new Window(new string[0]))
            {
                window.Destination.Text = @"D:\PSP Maps";
                Capture(window, Path.Combine(dir, "main-en"));
                window.AddFiles(files);
                Capture(window, Path.Combine(dir, "selected-en"));
                using (var dialog = new Guide()) Capture(dialog, Path.Combine(dir, "help-en"));
                window.LanguageMenu.Items["fr"].PerformClick();
                if (window.Text != "Cartes pour PSP" || Languages.T("HELP") != "Aide" ||
                    Languages.T("EXPORT") != "Export map" || Languages.F("LOG_SOURCE", "map.pbf") != "Source — map.pbf" ||
                    Languages.T("DEFAULT_FOLDER") != "PSP Maps") return 11;
            }
            Languages.Initialize(scratch, preference);
            if (Languages.Current != "fr") return 12;
            File.Delete(Path.Combine(packs, "fr.ini"));
            Languages.Initialize(scratch, preference);
            if (Languages.Current != "ru") return 13;
            Art.Scale = 1.5f;
            Catalog(dir, "-scaled");
            MapFormat(dir, "-scaled");
            using (var window = new Window(files)) Capture(window, Path.Combine(dir, "scaled"));
            Languages.Use("en");
            using (var window = new Window(files)) Capture(window, Path.Combine(dir, "scaled-en"));
            Console.WriteLine("OK");
            return 0;
        }
    }
}
