using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Linq;
using System.Windows.Forms;

namespace Exporter
{
    internal static class Tests
    {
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

            if (args[0] == "export" || args[0] == "cancel" || args[0] == "fail")
            {
                Languages.Use("en");
                return Export(args[1], args[2], args[3], args[0]);
            }
            string dir = args[1];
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
                using (var dialog = new Positions(window.Settings)) Capture(dialog, Path.Combine(dir, "coords"));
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
            if (Languages.Worker("Недостаточно места в папке установки.") != "Insufficient space in the installation folder." ||
                Languages.Worker("Платные участки и покрытие дорог") != "Reading tolls and road surfaces" ||
                Languages.Worker("Маршруты общественного транспорта") != "Reading public transport routes" ||
                Languages.Worker("Парковки и подъезды") != "Reading car parks and entrances" ||
                Languages.Worker("Варианты маршрута · пешком") != "Routing options · walking" ||
                Languages.Worker("Не удалось подготовить варианты маршрута (road_options, код 1).") !=
                    "Could not prepare routing options (road_options, code 1)." ||
                Languages.Worker("Границы 1/2 · Район.osm.pbf") != "Checking boundaries 1/2 · Район.osm.pbf" ||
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
                using (var dialog = new Positions(window.Settings)) Capture(dialog, Path.Combine(dir, "coords-en"));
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
            using (var window = new Window(files)) Capture(window, Path.Combine(dir, "scaled"));
            Languages.Use("en");
            using (var window = new Window(files)) Capture(window, Path.Combine(dir, "scaled-en"));
            Console.WriteLine("OK");
            return 0;
        }
    }
}
