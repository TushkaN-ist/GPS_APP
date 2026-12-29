using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.Linq;
using System.Net.Http;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;
using static Exporter.Art;
using static Exporter.Languages;

namespace Exporter
{
    internal sealed class RegionPicker : Canvas
    {
        internal readonly Field Query;
        internal readonly ContextMenuStrip AreaMenu = new ContextMenuStrip();
        private readonly ActionButton area, savedFiles;
        private string group;
        internal readonly ListBox Rows;
        internal readonly CheckBox OnlySelected;
        private readonly ActionButton download, cancel, folder;
        private readonly List<MapRegion> selected = new List<MapRegion>();
        private readonly HashSet<MapRegion> saved = new HashSet<MapRegion>();
        private readonly string cache;
        private CancellationTokenSource active;
        private bool filtering, closing;
        private string error = "", status = "", details = "";
        private int percent;
        internal string[] Files { get; private set; } = Array.Empty<string>();
        internal bool Busy => active != null;
        internal int Chosen => selected.Count;

        internal RegionPicker(string directory = null) : base(836, 622, T("DL_TITLE"))
        {
            cache = directory ?? MapRegion.Cache;
            Query = new Field(this, 24, 83, 370, T("DL_SEARCH"), T("DL_SEARCH"), true);
            area = new ActionButton(this, 409, 83, 224, 40, T("DL_ALL"), Symbol.Layers, Tone.Line,
                () => AreaMenu.Show(area, 0, area.Height));
            AreaMenu.Font = Art.Font(15);
            AreaMenu.MinimumSize = new Size(area.Width, 0);
            foreach (string key in new string[] { null }.Concat(MapRegion.All.Select(r => r.Area).Distinct().OrderBy(a => a)))
            {
                var item = new ToolStripMenuItem(key ?? T("DL_ALL")) { Checked = key == null };
                item.Click += (_, e) =>
                {
                    group = key;
                    area.Text = item.Text;
                    foreach (ToolStripMenuItem other in AreaMenu.Items) other.Checked = item == other;
                    Filter();
                };
                AreaMenu.Items.Add(item);
            }
            OnlySelected = new CheckBox
            {
                Bounds = R(650, 83, 164, 40), Text = T("DL_ONLY"), ForeColor = Ink,
                Font = Art.Font(14), Cursor = Cursors.Hand
            };
            Rows = new ListBox
            {
                Bounds = R(26, 163, 784, 288), BorderStyle = BorderStyle.None, IntegralHeight = false,
                SelectionMode = SelectionMode.MultiSimple, DrawMode = DrawMode.OwnerDrawFixed,
                ItemHeight = U(36), AccessibleName = T("DL_REGIONS"), Font = Art.Font(15),
                Cursor = Cursors.Hand, BackColor = White
            };
            Rows.Height = 8 * Rows.ItemHeight;
            Controls.AddRange(new Control[] { OnlySelected, Rows });
            Rows.DrawItem += DrawRow;
            Rows.SelectedIndexChanged += (_, e) => Choose();
            Query.TextChanged += (_, e) => Filter();
            OnlySelected.CheckedChanged += (_, e) => Filter();
            folder = new ActionButton(this, 24, 556, 200, 44, T("DL_FOLDER"), Symbol.Folder, Tone.Line, OpenFolder);
            savedFiles = new ActionButton(this, 236, 556, 210, 44, T("DL_OFFLINE"), Symbol.Check, Tone.Subtle, UseSaved);
            cancel = new ActionButton(this, 461, 556, 132, 44, T("CANCEL"), Symbol.None, Tone.Line, CancelOrClose);
            download = new ActionButton(this, 605, 556, 207, 44, T("DL_GET"), Symbol.Download, Tone.Primary, Start);
            AcceptButton = download;
            ReadCache();
            Filter();
        }

        protected override void Dispose(bool disposing)
        {
            if (disposing) AreaMenu.Dispose();
            base.Dispose(disposing);
        }

        private void ReadCache()
        {
            saved.Clear();
            foreach (var r in MapRegion.All)
                if (File.Exists(Path.Combine(cache, r.FileName))) saved.Add(r);
            Rows.Invalidate();
        }

        private void Filter()
        {
            if (filtering || Busy) return;
            filtering = true;
            Rows.BeginUpdate();
            try
            {
                Rows.Items.Clear();
                var matches = OnlySelected.Checked ? selected : MapRegion.Search(Query.Text, group);
                foreach (var r in matches)
                {
                    int i = Rows.Items.Add(r);
                    if (selected.Contains(r)) Rows.SetSelected(i, true);
                }
                Rows.Visible = Rows.Items.Count > 0;
                if (Rows.Items.Count > 0) Rows.TopIndex = 0;
            }
            finally { Rows.EndUpdate(); filtering = false; }
            UpdateControls();
        }

        private void Choose()
        {
            if (filtering || Busy) return;
            // Keep selections on other pages, even if a search temporarily hides them.
            for (int i = 0; i < Rows.Items.Count; i++)
            {
                var region = (MapRegion)Rows.Items[i];
                if (!Rows.GetSelected(i)) selected.Remove(region);
                else if (!selected.Contains(region)) selected.Add(region);
            }
            error = "";
            if (OnlySelected.Checked && IsHandleCreated)
                BeginInvoke((Action)(() => { if (!IsDisposed) Filter(); }));
            UpdateControls();
        }

        private void UpdateControls()
        {
            Query.Enabled = area.Enabled = !Busy && !OnlySelected.Checked;
            OnlySelected.Enabled = Rows.Enabled = folder.Enabled = !Busy;
            savedFiles.Visible = !Busy && selected.Count > 0 && selected.All(saved.Contains);
            cancel.Enabled = !Busy || !active.IsCancellationRequested;
            download.Enabled = !Busy && selected.Count > 0;
            download.Text = error.Length > 0 ? T("DL_RETRY") : T("DL_GET");
            Invalidate();
        }

        internal void UseSaved()
        {
            // Explicit offline choice. Never silently substitute cached data on a failed download.
            ReadCache();
            if (!selected.All(saved.Contains)) { UpdateControls(); return; }
            Files = selected.Select(r => Path.Combine(cache, r.FileName)).ToArray();
            DialogResult = DialogResult.OK;
        }

        private void DrawRow(object sender, DrawItemEventArgs e)
        {
            if (e.Index < 0 || e.Index >= Rows.Items.Count) return;
            var region = (MapRegion)Rows.Items[e.Index];
            int y = (int)Math.Round(e.Bounds.Y / Art.Scale);
            bool check = (e.State & DrawItemState.Selected) != 0;
            var g = e.Graphics;
            using (var bg = new SolidBrush(check ? BlueTint : White)) g.FillRectangle(bg, e.Bounds);
            Round(g, 11, y + 9, 18, 18, 4, check ? Blue : White, check ? Blue : Hex(0x9CB1C5));
            if (check) Glyph(g, Symbol.Check, 12, y + 10, 16, White);
            Art.Text(g, region.Name, 41, y, 287, 36, check ? Blue : Ink, 14, check);
            Art.Text(g, region.Area, 335, y, 155, 36, Muted, 13);
            Art.Text(g, region.Provider, 494, y, 93, 36, Muted, 13);
            if (saved.Contains(region)) Art.Text(g, T("DL_SAVED"), 587, y, 81, 36, Green, 13, true);
            Art.Text(g, Window.SizeLabel(region.Estimate), 665, y, 87, 36, Ink, 13, false, TextFormatFlags.Right);
            Rule(g, 8, y + 35, 746);
            if ((e.State & DrawItemState.Focus) != 0 && Rows.Focused) e.DrawFocusRectangle();
        }

        private void OpenFolder()
        {
            try
            {
                Directory.CreateDirectory(cache);
                Process.Start(new ProcessStartInfo(cache) { UseShellExecute = true });
            }
            catch (Exception ex) { MessageBox.Show(this, ex.Message, T("OPEN_ERROR"), MessageBoxButtons.OK, MessageBoxIcon.Warning); }
        }

        protected override void OnActivated(EventArgs e)
        {
            base.OnActivated(e);
            if (!Busy) { ReadCache(); UpdateControls(); }
        }

        internal void CancelOrClose()
        {
            if (!Busy) { Close(); return; }
            active.Cancel();
            status = T("CANCELLING");
            UpdateControls();
        }

        protected override void OnFormClosing(FormClosingEventArgs e)
        {
            if (Busy && e.CloseReason != CloseReason.WindowsShutDown && e.CloseReason != CloseReason.TaskManagerClosing)
            {
                closing = true;
                e.Cancel = true;
                CancelOrClose();
            }
            base.OnFormClosing(e);
        }

        private async void Start()
        {
            using (var client = new RegionDownload()) await DownloadAsync(client);
        }

        internal async Task DownloadAsync(RegionDownload client)
        {
            if (Busy || selected.Count == 0) return;
            Files = Array.Empty<string>();
            string[] pending = new string[selected.Count];
            active = new CancellationTokenSource();
            var token = active.Token;
            error = ""; percent = 0;
            UpdateControls();
            try
            {
                for (int i = 0; i < selected.Count; i++)
                {
                    token.ThrowIfCancellationRequested();
                    var region = selected[i];
                    int index = i;
                    status = $"{i + 1} / {selected.Count}    {region.Name}   ·   {region.Provider}";
                    details = T("DL_CONNECT");
                    percent = 0;
                    Invalidate();
                    var progress = new Progress<DownloadProgress>(p =>
                    {
                        if (!Busy || active.Token != token || token.IsCancellationRequested || pending[index] != null || IsDisposed) return;
                        percent = p.Total > 0 ? (int)Math.Min(100, 100.0 * p.Received / p.Total) : 0;
                        details = (p.Checking ? T("DL_CHECKING") : T("DL_RECEIVING")) + "   " +
                            Window.SizeLabel(p.Received) + (p.Total > 0 ? " / " + Window.SizeLabel(p.Total) + "   ·   " + percent + " %" : "");
                        Invalidate(R(20, 458, 796, 80));
                    });
                    pending[i] = await client.FetchAsync(region.Source, Path.Combine(cache, region.FileName), progress, token);
                }
                token.ThrowIfCancellationRequested();
                Files = pending;
            }
            catch (OperationCanceledException) when (token.IsCancellationRequested) { }
            catch (Exception ex)
            {
                error = ex is HttpRequestException ? T("DL_NETWORK") + " " + ex.Message : ex.Message;
            }
            finally
            {
                active.Dispose();
                active = null;
                if (!IsDisposed) { ReadCache(); UpdateControls(); }
            }
            if (IsDisposed) return;
            if (closing) Close();
            else if (Files.Length > 0) DialogResult = DialogResult.OK;
        }

        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            Art.Text(g, T("DL_TITLE"), 24, 12, 550, 36, Ink, 22, true);
            Art.Text(g, T("DL_HELP"), 24, 48, 788, 25, Muted, 14);
            Query.Frame(g);
            Art.Text(g, T("DL_REGIONS"), 67, 129, 280, 30, Muted, 13, true);
            Art.Text(g, T("DL_AREA"), 361, 129, 156, 30, Muted, 13, true);
            Art.Text(g, T("DL_SOURCE"), 520, 129, 122, 30, Muted, 13, true);
            Art.Text(g, T("DL_SIZE"), 658, 129, 120, 30, Muted, 13, true, TextFormatFlags.Right);
            Round(g, 24, 160, 788, 6 + (int)Math.Ceiling(Rows.Height / Art.Scale), 7, White, Border);
            if (Rows.Items.Count == 0)
                Art.Text(g, OnlySelected.Checked ? T("DL_NONE") : T("DL_EMPTY"), 32, 280, 770, 44, Muted, 15, false, TextFormatFlags.HorizontalCenter);
            if (Busy)
            {
                Art.Text(g, status, 24, 460, 788, 26, Ink, 15, true);
                Art.Text(g, details, 24, 486, 788, 24, Muted);
                Round(g, 24, 518, 788, 7, 4, Back);
                if (percent > 0) Round(g, 24, 518, (int)Math.Round(7.88 * percent), 7, 4, Blue);
            }
            else if (error.Length > 0)
            {
                Art.Text(g, status, 24, 465, 788, 30, Red, 15, true);
                Art.Text(g, error, 24, 496, 788, 32, Red);
            }
            else
            {
                Art.Text(g, F("DL_COUNT", selected.Count.ToString(), Window.SizeLabel(selected.Sum(r => r.Estimate))),
                         24, 465, 788, 30, Ink, 16, true);
                bool wide = selected.Any(r => r.Wide);
                Art.Text(g, wide ? T("DL_WIDE") : savedFiles.Visible ? T("DL_LOCAL_HINT") : T("DL_HINT"),
                         24, 496, 788, 32, wide ? Blue : Muted);
            }
            Rule(g, 24, 537, 788);
        }
    }
}
