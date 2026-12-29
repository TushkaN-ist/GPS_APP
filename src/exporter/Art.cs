using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.IO;
using System.Windows.Forms;

namespace Exporter
{
    internal static class Art
    {
        public static readonly Color Ink = Hex(0x132A41), Muted = Hex(0x597087),
            Quiet = Hex(0x61778B), Border = Hex(0xD4DFE9), Back = Hex(0xF1F5F9),
            Navy = Hex(0x102944), White = Color.White, Blue = Hex(0x1359D9),
            BlueTint = Hex(0xEFF5FF), Mint = Hex(0x6CE9CB), Green = Hex(0x047968),
            Red = Hex(0xBB3043);
        public static Color Hex(int rgb) => Color.FromArgb(unchecked((int)0xff000000) | rgb);
        private static readonly Dictionary<int, Font> fonts = new Dictionary<int, Font>();
        internal static float Scale = 1;
        public static int U(float d) => (int)Math.Round(d * Scale);
        public static Rectangle R(int x, int y, int w, int h) => new Rectangle(U(x), U(y), U(w), U(h));
        public static Font Font(int size = 14, bool bold = false)
        {
            int key = U(size) * 2 + (bold ? 1 : 0);
            if (!fonts.TryGetValue(key, out Font font))
                fonts[key] = font = new Font(bold ? "Segoe UI Semibold" : "Segoe UI", U(size), FontStyle.Regular, GraphicsUnit.Pixel);
            return font;
        }

        public static void Text(Graphics g, string text, int x, int y, int w, int h, Color c, int size = 14, bool bold = false,
                                TextFormatFlags flags = TextFormatFlags.Left)
        {
            TextRenderer.DrawText(g, text, Font(size, bold), R(x, y, w, h), c, flags | TextFormatFlags.EndEllipsis |
                TextFormatFlags.SingleLine | TextFormatFlags.NoPadding | TextFormatFlags.NoPrefix | TextFormatFlags.VerticalCenter);
        }

        public static GraphicsPath Box(Rectangle r, int radius)
        {
            int d = Math.Min(Math.Min(r.Width, r.Height), radius * 2);
            var path = new GraphicsPath();
            if (d < 2) { path.AddRectangle(r); return path; }
            path.AddArc(r.Left, r.Top, d, d, 180, 90);
            path.AddArc(r.Right - d, r.Top, d, d, 270, 90);
            path.AddArc(r.Right - d, r.Bottom - d, d, d, 0, 90);
            path.AddArc(r.Left, r.Bottom - d, d, d, 90, 90);
            path.CloseFigure();
            return path;
        }

        public static void Round(Graphics g, int x, int y, int w, int h, int radius, Color bg, Color? border = null, bool dash = false)
        {
            var r = R(x, y, w, h);
            r.Width--; r.Height--;
            if (r.Width < 1 || r.Height < 1) return;
            g.SmoothingMode = SmoothingMode.AntiAlias;
            using (var path = Box(r, U(radius)))
            using (var b = new SolidBrush(bg))
            {
                g.FillPath(b, path);
                if (!border.HasValue) return;
                using (var p = new Pen(border.Value, Math.Max(1f, Scale)))
                {
                    if (dash) p.DashPattern = new float[] { 5, 4 };
                    g.DrawPath(p, path);
                }
            }
        }

        public static void Rule(Graphics g, int x, int y, int w)
        {
            using (var b = new SolidBrush(Hex(0xE2E9F0))) g.FillRectangle(b, R(x, y, w, 1));
        }

        public static void Logo(Graphics g, float x, float y, float side, bool tile = false)
        {
            var state = g.Save();
            g.SmoothingMode = SmoothingMode.AntiAlias;
            g.TranslateTransform(x, y); g.ScaleTransform(side / 64f, side / 64f);
            if (tile)
            {
                using (var path = Box(new Rectangle(0, 0, 64, 64), 14))
                using (var b = new SolidBrush(Navy)) g.FillPath(b, path);
                g.TranslateTransform(6, 6); g.ScaleTransform(0.81f, 0.81f);
            }
            void Poly(int rgb, params PointF[] pts) { using (var b = new SolidBrush(Hex(rgb))) g.FillPolygon(b, pts); }
            Poly(0x38BFAD, new PointF(3, 14), new PointF(22, 6), new PointF(22, 50), new PointF(3, 58));
            Poly(0x93F5DA, new PointF(22, 6), new PointF(42, 14), new PointF(42, 58), new PointF(22, 50));
            Poly(0x49D4BD, new PointF(42, 14), new PointF(61, 6), new PointF(61, 50), new PointF(42, 58));
            PointF[] arrow = { new PointF(15, 35), new PointF(47, 15), new PointF(35, 51), new PointF(29, 36) };
            using (var p = new Pen(Navy, 5) { LineJoin = LineJoin.Round })
                g.DrawPolygon(p, arrow);
            g.FillPolygon(Brushes.White, arrow);
            g.Restore(state);
        }

        // Decorative contour lines and a sample road, never shown as an input preview.
        public static void Header(Graphics g, int width)
        {
            using (var b = new SolidBrush(Navy)) g.FillRectangle(b, R(0, 0, width, 100));
            var state = g.Save();
            g.SetClip(R(0, 0, width, 100)); g.ScaleTransform(Scale, Scale);
            g.SmoothingMode = SmoothingMode.AntiAlias;
            using (var p = new Pen(Hex(0x20435C), 1.2f))
            {
                for (int i = 0; i < 17; i++)
                {
                    float d = i * 13;
                    g.DrawBezier(p, 373 + d, 113, 452 + d, 39, 419 + d, -56, 638 + d, 18);
                    g.DrawBezier(p, 638 + d, 18, 730 + d, 59, 845 + d, -46, 881 + d, -72);
                    g.DrawBezier(p, 525 + d, 135, 687 + d, 141, 606 + d, 66, 735 + d, 73);
                    g.DrawBezier(p, 735 + d, 73, 790 + d, 79, 819 + d, 48, 883 + d, 34);
                }
            }
            var route = new Point[]{new Point(409,107),new Point(458,64),new Point(524,64),
                new Point(549,39),new Point(592,39),new Point(627,74),new Point(645,74),new Point(664,55)};
            using (var bg = new Pen(Hex(0x12304C), 12) { LineJoin = LineJoin.Round })
            using (var stroke = new Pen(Hex(0x2BB9A5), 3.7f) { LineJoin = LineJoin.Round })
            {
                g.DrawLines(bg, route); g.DrawLines(stroke, route);
            }
            using (var brush = new SolidBrush(Navy))
            using (var accent = new SolidBrush(Mint))
            {
                g.FillEllipse(accent, 656, 47, 16, 16);
                g.FillEllipse(brush, 660, 51, 8, 8);
                g.FillPolygon(brush, new[] { new Point(480, 48), new Point(509, 64), new Point(480, 80), new Point(485, 64) });
                g.FillPolygon(Brushes.White, new[] { new Point(485, 54), new Point(504, 64), new Point(485, 74), new Point(489, 64) });
            }
            g.Restore(state);
        }

        public static void Glyph(Graphics g, Symbol kind, int x, int y, int size, Color color)
        {
            if (kind == Symbol.None) return;
            var state = g.Save();
            g.SmoothingMode = SmoothingMode.AntiAlias;
            g.TranslateTransform(U(x), U(y)); g.ScaleTransform(U(size) / 24f, U(size) / 24f);
            using (var p = new Pen(color, 1.9f) { StartCap = LineCap.Round, EndCap = LineCap.Round, LineJoin = LineJoin.Round })
            {
                void Lines(params int[] coords)
                {
                    var q = new Point[coords.Length / 2];
                    for (int i = 0; i < q.Length; i++) q[i] = new Point(coords[i * 2], coords[i * 2 + 1]);
                    g.DrawLines(p, q);
                }
                switch (kind)
                {
                    case Symbol.Folder:
                        Lines(2, 20, 2, 5, 9, 5, 11, 8, 20, 8, 20, 11);
                        Lines(2, 20, 6, 11, 23, 11, 19, 20, 2, 20); break;
                    case Symbol.Add: Lines(5, 12, 19, 12); Lines(12, 5, 12, 19); break;
                    case Symbol.Close: Lines(6, 6, 18, 18); Lines(6, 18, 18, 6); break;
                    case Symbol.Check: Lines(4, 12, 10, 18, 21, 6); break;
                    case Symbol.Log:
                        Lines(5, 3, 19, 3, 19, 21, 5, 21, 5, 3);
                        Lines(9, 8, 15, 8); Lines(9, 12, 15, 12); Lines(9, 16, 13, 16); break;
                    case Symbol.Globe:
                        g.DrawEllipse(p, 2, 2, 20, 20);
                        g.DrawEllipse(p, 8, 2, 8, 20);
                        Lines(2, 12, 22, 12); break;
                    case Symbol.Help:
                        g.DrawEllipse(p, 2, 2, 20, 20);
                        g.DrawBezier(p, 9, 9, 9, 5, 16, 5, 15, 10);
                        g.DrawBezier(p, 15, 10, 15, 11, 12, 11, 12, 14);
                        Lines(12, 17, 12, 17 + 1); break;
                    case Symbol.Info:
                        g.DrawEllipse(p, 2, 2, 20, 20);
                        Lines(12, 7, 12, 8); Lines(12, 11, 12, 17); break;
                    case Symbol.Map:
                        Lines(2, 6, 9, 3, 15, 6, 22, 3, 22, 18, 15, 21, 9, 18, 2, 21, 2, 6);
                        Lines(9, 3, 9, 18); Lines(15, 6, 15, 21); break;
                    case Symbol.Export:
                        Lines(4, 12, 4, 20, 20, 20, 20, 12); Lines(12, 15, 12, 3);
                        Lines(6, 9, 12, 3, 18, 9); break;
                    case Symbol.Download:
                        Lines(4, 16, 4, 21, 20, 21, 20, 16); Lines(12, 3, 12, 15);
                        Lines(6, 9, 12, 15, 18, 9); break;
                    case Symbol.Right: Lines(9, 5, 16, 12, 9, 19); break;
                    case Symbol.Layers:
                        Lines(2, 7, 12, 2, 22, 7, 12, 12, 2, 7);
                        Lines(2, 12, 12, 17, 22, 12); Lines(2, 17, 12, 22, 22, 17); break;
                    case Symbol.Pin:
                        g.DrawEllipse(p, 9, 7, 6, 6);
                        g.DrawBezier(p, 12, 22, 9, 20, 1, 13, 5, 6);
                        g.DrawBezier(p, 5, 6, 8, 1, 16, 1, 19, 6);
                        g.DrawBezier(p, 19, 6, 23, 13, 15, 20, 12, 22); break;
                    case Symbol.Stop:
                        using (var b = new SolidBrush(color)) g.FillRectangle(b, 5, 5, 14, 14); break;
                }
            }
            g.Restore(state);
        }
    }

    internal enum Symbol { None, Folder, Add, Close, Check, Log, Help, Info, Map, Export, Download, Right, Layers, Pin, Stop, Globe }
}
