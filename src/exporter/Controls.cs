using static Exporter.Languages;
using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.IO;
using System.Runtime.InteropServices;
using System.Windows.Forms;
using static Exporter.Art;

namespace Exporter
{
    internal enum Tone { Line, Primary, Subtle, Header, Danger }

    internal sealed class ActionButton : Button
    {
        private bool hot;
        private readonly int w, h;
        public Tone Tone;
        public Symbol Symbol;

        public ActionButton(Control parent, int x, int y, int width, int height, string label, Symbol icon, Tone tone, Action click)
        {
            w = width; h = height;
            Symbol = icon; Tone = tone; Text = label;
            FlatStyle = FlatStyle.Flat; FlatAppearance.BorderSize = 0;
            BackColor = tone == Tone.Header ? Navy : White;
            ForeColor = Ink; Cursor = Cursors.Hand; UseVisualStyleBackColor = false;
            SetStyle(ControlStyles.UserPaint | ControlStyles.OptimizedDoubleBuffer | ControlStyles.AllPaintingInWmPaint, true);
            Bounds = R(x, y, w, h);
            Click += (_, e) => click();
            parent.Controls.Add(this);
        }

        protected override void OnMouseEnter(EventArgs e) { hot = true; Invalidate(); base.OnMouseEnter(e); }
        protected override void OnMouseLeave(EventArgs e) { hot = false; Invalidate(); base.OnMouseLeave(e); }
        protected override void OnPaint(PaintEventArgs e)
        {
            Graphics g = e.Graphics;
            bool hover = Enabled && (hot || Focused);
            Color bg = White, fg = Blue, edge = Border;
            switch (Tone)
            {
                case Tone.Primary: fg = White; edge = bg = hover ? Hex(0x0848BA) : Blue; break;
                case Tone.Header: fg = White; edge = Hex(0x56748E); bg = hover ? Hex(0x345975) : Navy; break;
                case Tone.Danger: fg = Red; edge = Hex(0xFFD4D7); bg = hover ? Hex(0xFFE0E3) : Hex(0xFFF4F5); break;
                case Tone.Subtle: edge = bg = hover ? Hex(0xDBE9FF) : BlueTint; break;
                default: if (hover) { bg = BlueTint; edge = Blue; } break;
            }
            if (!Enabled)
            {
                bg = edge = Hex(0xE5ECF3);
                fg = Hex(0x697F93);
            }
            g.Clear(BackColor);
            Round(g, 0, 0, w, h, 8, bg, edge);
            int size = h >= 44 ? 16 : 14;
            int icon = Symbol == Symbol.None ? 0 : (h >= 44 ? 21 : 18);
            int labelWidth = (int)Math.Ceiling(TextRenderer.MeasureText(g, Text, Art.Font(size, true), new Size(1000, 100),
                TextFormatFlags.NoPadding | TextFormatFlags.SingleLine | TextFormatFlags.NoPrefix).Width / Art.Scale);
            int gap = labelWidth > 0 && icon != 0 ? 8 : 0, left = Math.Max(4, (w - icon - gap - labelWidth) / 2);
            Glyph(g, Symbol, left, (h - icon) / 2, icon, fg);
            if (labelWidth > 0) Art.Text(g, Text, left + icon + gap, -1, w - left - icon - gap - 3, h, fg, size, true);
            if (Focused && ShowFocusCues)
            {
                var rect = ClientRectangle;
                rect.Inflate(-U(4), -U(4));
                ControlPaint.DrawFocusRectangle(g, rect, fg, bg);
            }
        }
    }

    internal sealed class Field : TextBox
    {
        [DllImport("user32.dll", CharSet = CharSet.Unicode)]
        private static extern IntPtr SendMessage(IntPtr hWnd, uint msg, IntPtr wParam, string lParam);
        private const uint EM_SETCUEBANNER = 0x1501;
        private string cue;
        private readonly bool hintOnFocus;
        private readonly int x, y, w;

        public Field(Control parent, int left, int top, int width, string name, string hint, bool hintOnFocus = false)
        {
            this.hintOnFocus = hintOnFocus;
            x = left; y = top; w = width; cue = hint;
            Font = Art.Font(15); ForeColor = Ink; BackColor = White;
            AccessibleName = name; BorderStyle = BorderStyle.None;
            Bounds = R(x + 12, y + 9, w - 24, 24);
            Top = U(y) + (U(40) - Height) / 2;
            GotFocus += (_, e) => parent.Invalidate(R(x, y, w, 40));
            LostFocus += (_, e) => parent.Invalidate(R(x, y, w, 40));
            parent.Controls.Add(this);
        }
        public void SetLabels(string name, string hint)
        {
            AccessibleName = name;
            cue = hint;
            if (IsHandleCreated) SendMessage(Handle, EM_SETCUEBANNER, hintOnFocus ? new IntPtr(1) : IntPtr.Zero, cue);
        }
        protected override void OnHandleCreated(EventArgs e)
        {
            base.OnHandleCreated(e);
            SetLabels(AccessibleName, cue);
        }
        public void Frame(Graphics g) => Round(g, x, y, w, 40, 7, White, Focused ? Blue : Border);
    }

    internal sealed class FileList : ListBox
    {
        private readonly Action<int> remove;
        private readonly ToolTip tips;
        private int current = -1;

        public FileList(Control parent, ToolTip tooltip, Action<int> onRemove)
        {
            remove = onRemove; tips = tooltip;
            AccessibleName = T("INPUT_ACCESS");
            DrawMode = DrawMode.OwnerDrawFixed; BorderStyle = BorderStyle.None;
            IntegralHeight = false; ItemHeight = U(38);
            Bounds = R(48, 180, 522, 114); Height = ItemHeight * 3;
            Font = Art.Font(); BackColor = White;
            parent.Controls.Add(this);
        }

        protected override void OnDrawItem(DrawItemEventArgs e)
        {
            if (e.Index < 0 || e.Index >= Items.Count) return;
            var file = (FileInfo)Items[e.Index];
            int w = (int)Math.Floor(e.Bounds.Width / Art.Scale);
            var g = e.Graphics;
            bool selected = (e.State & DrawItemState.Selected) != 0;
            using (var bg = new SolidBrush(selected ? BlueTint : White)) g.FillRectangle(bg, e.Bounds);
            int y = (int)Math.Round(e.Bounds.Y / Art.Scale);
            Glyph(g, Symbol.Map, 10, y + 9, 20, Blue);
            Art.Text(g, MapRegion.FromCache(file.FullName)?.Name ?? file.Name, 40, y, w - 173, 38, Ink);
            Art.Text(g, Window.SizeLabel(file.Length), w - 128, y, 82, 38, Muted, 13, false, TextFormatFlags.Right);
            if (Enabled) Glyph(g, Symbol.Close, w - 30, y + 9, 20, Muted);
            Rule(g, 8, y + 37, w - 16);
            if (Focused && selected) e.DrawFocusRectangle();
        }

        protected override void OnMouseMove(MouseEventArgs e)
        {
            base.OnMouseMove(e);
            int i = IndexFromPoint(e.Location);
            if (i == current) return;
            current = i;
            tips.SetToolTip(this, i < 0 ? null : ((FileInfo)Items[i]).FullName);
        }
        protected override void OnMouseDown(MouseEventArgs e)
        {
            base.OnMouseDown(e);
            int i = IndexFromPoint(e.Location);
            if (e.Button == MouseButtons.Left && i >= 0 && e.X >= ClientSize.Width - U(38)) { current = -1; remove(i); }
        }
        protected override void OnKeyDown(KeyEventArgs e)
        {
            if (e.KeyCode == Keys.Delete && SelectedIndex >= 0) { current = -1; remove(SelectedIndex); e.Handled = true; }
            base.OnKeyDown(e);
        }
    }

    internal class Canvas : Form
    {
        public Canvas(int w, int h, string title)
        {
            Text = title;
            StartPosition = FormStartPosition.CenterParent;
            AutoScaleMode = AutoScaleMode.None; Font = Art.Font();
            FormBorderStyle = FormBorderStyle.FixedSingle;
            MaximizeBox = false; MinimizeBox = false;
            ShowInTaskbar = false; DoubleBuffered = true;
            BackColor = White; ClientSize = new Size(U(w), U(h));
            KeyPreview = true;
        }
        protected override bool ProcessCmdKey(ref Message msg, Keys key)
        {
            if (key == Keys.Escape && !ShowInTaskbar) { Close(); return true; }
            return base.ProcessCmdKey(ref msg, key);
        }
    }
}
