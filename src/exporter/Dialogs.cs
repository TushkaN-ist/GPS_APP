using static Exporter.Languages;
using System;
using System.Drawing;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text;
using System.Windows.Forms;
using static Exporter.Art;

namespace Exporter
{
    internal sealed class Positions : Canvas
    {
        private readonly Settings settings;
        internal readonly RadioButton Package, Folders;
        internal readonly Field Volume;
        private readonly CheckBox center, demo;
        private readonly Field[] coords = new Field[6];
        private string error = "";
        private bool volumeError;

        public Positions(Settings value) : base(572, 646, T("COORD_TITLE"))
        {
            settings = value;
            Package = FormatOption(T("FORMAT_PACKAGE"), 29, 206, value.Container);
            Folders = FormatOption(T("FORMAT_FOLDERS"), 243, 301, !value.Container);
            Volume = new Field(this, 404, 101, 90, T("VOLUME_LIMIT") + " · " + T("UNIT_MIB"), "1–2047");
            Volume.Text = value.VolumeMiB.ToString(CultureInfo.InvariantCulture);
            Volume.TextChanged += (_, e) => { volumeError = false; Invalidate(); };
            center = Toggle(T("SET_CENTER"), 261, value.Center != null);
            Pair(0, T("CENTER"), 303, value.Center, 0);
            demo = Toggle(T("SET_DEMO"), 365, value.Demo != null);
            Pair(2, T("START"), 407, value.Demo, 0);
            Pair(4, T("FINISH"), 459, value.Demo, 2);
            Package.CheckedChanged += (_, e) => UpdateState();
            center.CheckedChanged += (_, e) => UpdateState();
            demo.CheckedChanged += (_, e) => UpdateState();
            AcceptButton = new ActionButton(this, 390, 577, 154, 44, T("APPLY"), Symbol.Check, Tone.Primary, Apply);
            CancelButton = new ActionButton(this, 266, 577, 112, 44, T("CANCEL"), Symbol.None, Tone.Line, Close);
            UpdateState();
        }
        private RadioButton FormatOption(string label, int x, int w, bool active)
        {
            var option = new RadioButton
            {
                Text = label, Bounds = R(x, 58, w, 32), Checked = active,
                Font = Art.Font(15, true), ForeColor = Ink, Cursor = Cursors.Hand
            };
            Controls.Add(option);
            return option;
        }
        private void UpdateState()
        {
            error = "";
            volumeError = false;
            Volume.Enabled = Package.Checked;
            for (int i = 0; i < coords.Length; i++) coords[i].Enabled = i < 2 ? center.Checked : demo.Checked;
            Invalidate();
        }

        private CheckBox Toggle(string label, int y, bool active)
        {
            var c = new CheckBox
            {
                Text = label,
                Bounds = R(29, y, 415, 32),
                Checked = active,
                FlatStyle = FlatStyle.Standard,
                Font = Art.Font(15, true),
                ForeColor = Ink,
                Cursor = Cursors.Hand
            };
            Controls.Add(c);
            return c;
        }
        private void Pair(int i, string title, int y, double[] values, int offset)
        {
            for (int n = 0; n < 2; n++)
            {
                string kind = n == 0 ? T("LAT") : T("LON");
                var f = new Field(this, 120 + n * 218, y, 206, title + ". " + kind, kind);
                if (values != null) f.Text = values[offset + n].ToString("0.########", CultureInfo.InvariantCulture);
                coords[i + n] = f;
            }
        }
        internal void Apply()
        {
            int limit = settings.VolumeMiB;
            if (Package.Checked && (!int.TryParse(Volume.Text.Trim(), NumberStyles.None,
                CultureInfo.InvariantCulture, out limit) || !Settings.ValidVolume(limit)))
            {
                volumeError = true;
                Volume.Focus(); Volume.SelectAll(); Invalidate(); return;
            }
            var values = new double[6];
            for (int i = 0; i < 6; i++)
            {
                if (!coords[i].Enabled || Settings.Coordinate(coords[i].Text, i % 2 == 0, out values[i])) continue;
                error = i % 2 == 0 ? T("BAD_LAT") : T("BAD_LON");
                coords[i].Focus(); coords[i].SelectAll(); Invalidate(); return;
            }
            if (demo.Checked && values[2] == values[4] && values[3] == values[5])
            {
                error = T("SAME_POINTS");
                Invalidate(); return;
            }
            settings.Container = Package.Checked;
            settings.VolumeMiB = limit;
            settings.Center = center.Checked ? values.Take(2).ToArray() : null;
            settings.Demo = demo.Checked ? values.Skip(2).ToArray() : null;
            DialogResult = DialogResult.OK;
        }
        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            Art.Text(g, T("FORMAT_TITLE"), 28, 16, 518, 36, Ink, 22, true);
            var color = Package.Checked ? Ink : Quiet;
            Art.Text(g, T("VOLUME_LIMIT"), 28, 101, 366, 40, color, 15);
            Volume.Frame(g);
            Art.Text(g, T("UNIT_MIB"), 504, 101, 42, 40, color, 15);
            Art.Text(g, volumeError ? T("E_VOLUME") : T(Package.Checked ? "FORMAT_HINT" : "FOLDERS_HINT"),
                28, 147, 518, 24, volumeError ? Red : Muted);
            Rule(g, 28, 182, 516);
            Art.Text(g, T("POSITIONS"), 28, 193, 518, 36, Ink, 20, true);
            Art.Text(g, T("COORD_TEXT"), 28, 229, 518, 24, Muted, 14);
            foreach (var field in coords) field.Frame(g);
            Art.Text(g, T("CENTER"), 28, 303, 92, 40, Ink, 15);
            Art.Text(g, T("START"), 28, 407, 92, 40, Ink, 15);
            Art.Text(g, T("FINISH"), 28, 459, 92, 40, Ink, 15);
            Art.Text(g, error.Length > 0 ? error : T("COORD_EXAMPLE"), 28, 510, 518, 23, error.Length > 0 ? Red : Muted);
            if (error.Length == 0) Art.Text(g, T("COORD_ROAD"), 28, 530, 518, 23, Muted);
            Rule(g, 28, 559, 516);
        }
    }

    internal sealed class Guide : Canvas
    {
        public Guide() : base(624, 526, T("HELP"))
        {
            AcceptButton = new ActionButton(this, 460, 459, 136, 42, T("OK"), Symbol.Check, Tone.Primary, Close);
        }
        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            Art.Text(g, T("GUIDE"), 28, 16, 580, 40, Ink, 22, true);
            void Step(int n, int y, string title, params string[] lines)
            {
                Round(g, 28, y, 30, 30, 15, BlueTint);
                Art.Text(g, n.ToString(), 28, y, 30, 28, Blue, 15, true, TextFormatFlags.HorizontalCenter);
                Art.Text(g, title, 72, y, 520, 30, Ink, 16, true);
                for (int i = 0; i < lines.Length; i++) Art.Text(g, lines[i], 72, y + 34 + i * 22, 524, 22, Muted);
            }
            Step(1, 76, T("GUIDE_1"),
                T("GUIDE_1A"),
                T("GUIDE_1B"),
                T("GUIDE_1C"));
            Step(2, 194, T("GUIDE_2"),
                T("GUIDE_2A"),
                T("GUIDE_2B"),
                T("GUIDE_2C"));
            Step(3, 312, T("GUIDE_3"),
                T("GUIDE_3A"),
                T("GUIDE_3B"),
                T("GUIDE_3C"));
            Rule(g, 28, 442, 568);
            Art.Text(g, T("CREDITS"), 28, 459, 420, 42, Quiet, 13);
        }
    }

    internal sealed class LogWindow : Canvas
    {
        private readonly TextBox view;
        private readonly ActionButton save, close;
        public LogWindow(string text) : base(850, 538, T("LOG"))
        {
            view = new TextBox
            {
                Bounds = R(24, 62, 802, 386),
                Font = new Font("Consolas", U(14), FontStyle.Regular, GraphicsUnit.Pixel),
                Multiline = true,
                ReadOnly = true,
                ScrollBars = ScrollBars.Vertical,
                BackColor = Back,
                BorderStyle = BorderStyle.None,
                ForeColor = Ink,
                Text = text,
                MaxLength = int.MaxValue
            };
            Controls.Add(view);
            save = new ActionButton(this, 24, 470, 166, 43, T("SAVE"), Symbol.Log, Tone.Line, Save);
            AcceptButton = close = new ActionButton(this, 678, 470, 148, 43, T("CLOSE"), Symbol.None, Tone.Primary, Close);
            Shown += (_, e) => End();
        }
        public void Localize()
        {
            Text = T("LOG");
            save.Text = T("SAVE");
            close.Text = T("CLOSE");
            Invalidate(true);
        }

        private void End() { view.SelectionStart = view.TextLength; view.SelectionLength = 0; view.ScrollToCaret(); }
        public void Add(string line)
        {
            if (view.TextLength > 120000) view.Text = view.Text.Substring(view.TextLength - 90000);
            view.AppendText(line);
        }
        private void Save()
        {
            using (var dlg = new SaveFileDialog { FileName = "PSP-export.txt", Filter = T("LOG_FILE") + "|*.txt", RestoreDirectory = true })
                if (dlg.ShowDialog(this) == DialogResult.OK)
                    try { File.WriteAllText(dlg.FileName, view.Text, Encoding.UTF8); }
                    catch (Exception ex) { MessageBox.Show(this, ex.Message, T("LOG_ERROR"), MessageBoxButtons.OK, MessageBoxIcon.Error); }
        }
        protected override void OnPaint(PaintEventArgs e)
        {
            Art.Text(e.Graphics, T("LOG"), 24, 12, 802, 40, Ink, 22, true);
            Round(e.Graphics, 14, 54, 822, 404, 8, Back);
        }
    }
}
