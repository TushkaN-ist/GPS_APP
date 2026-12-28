using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Security.Cryptography;

[assembly: DefaultDllImportSearchPaths(DllImportSearchPath.AssemblyDirectory)]

namespace GpsTools
{
    internal static class Art
    {
        // The vector compiler stores these IDs in maps. Add extra UI characters
        // to the separately indexed font instead of shifting existing glyphs.
        private static string Range(int first, int last) =>
            new string(Enumerable.Range(first, last - first + 1).Select(c => (char)c).ToArray());
        private static readonly string Letters = Range(32, 126) + Range(1040, 1103) + "Ёё©°";
        private static readonly string UiLetters = new string(
            (Range(0xc0, 0xff) + "ĄąĆćĘęŁłŃńŒœŚśŸŹźŻżČčŠšŽžĞğİıŞşҐґЄєІіЇїЎўӘәҒғҚқҢңӨөҰұҮүҺһ¡¿«»·–—‘’“”„…№")
            .Except(Letters).OrderBy(c => c).ToArray());

        // Public FreeType records, only the fields used here. Windows x64 has
        // 8-byte pointers and 4-byte FT_Long / FT_Pos. Use the pinned Win64 ABI.
        [StructLayout(LayoutKind.Explicit)]
        private struct Face
        {
            [FieldOffset(120)] public IntPtr Glyph;
            [FieldOffset(128)] public IntPtr Size;
        }

        [StructLayout(LayoutKind.Explicit)]
        private struct SizeMetrics
        {
            [FieldOffset(36)] public int Ascender;
            [FieldOffset(40)] public int Descender;
        }

        [StructLayout(LayoutKind.Sequential)]
        private struct ScriptMap
        {
            public IntPtr Face;
            public IntPtr Map;
        }

        [StructLayout(LayoutKind.Explicit)]
        private struct Slot
        {
            [FieldOffset(88)] public int AdvanceX;
            [FieldOffset(104)] public int Rows;
            [FieldOffset(108)] public int Width;
            [FieldOffset(112)] public int Pitch;
            [FieldOffset(120)] public IntPtr Buffer;
            [FieldOffset(130)] public byte PixelMode;
            [FieldOffset(144)] public int Left;
            [FieldOffset(148)] public int Top;
        }

        private const string FreeType = "freetype.dll";
        [DllImport(FreeType)] private static extern int FT_Init_FreeType(out IntPtr library);
        [DllImport(FreeType)] private static extern int FT_Done_FreeType(IntPtr library);
        [DllImport(FreeType)] private static extern int FT_New_Memory_Face(
            IntPtr library, IntPtr bytes, int length, int index, out IntPtr face);
        [DllImport(FreeType)] private static extern int FT_Done_Face(IntPtr face);
        [DllImport(FreeType)] private static extern int FT_Set_Pixel_Sizes(IntPtr face, uint width, uint height);
        [DllImport(FreeType)] private static extern int FT_Set_Var_Design_Coordinates(IntPtr face, uint count, ref int weight);
        [DllImport(FreeType)] private static extern int FT_Load_Char(IntPtr face, uint character, int flags);
        [DllImport(FreeType)] private static extern int FT_Property_Get(IntPtr library, string module,
            string property, ref ScriptMap value);
        [DllImport(FreeType)] private static extern int FT_Get_Char_Index(IntPtr face, uint character);

        private static void CheckLibrary()
        {
            // Some FreeType builds for .NET change the native record layout.
            const string expected = "1B7CF9E5080AFEE38F52D8A0C65BEF79E8042030850C9B6FAE1515D55E378CF0";
            string path = Path.Combine(AppDomain.CurrentDomain.BaseDirectory, FreeType);
            if (Environment.Is64BitProcess && File.Exists(path))
            {
                using (var file = File.OpenRead(path))
                using (var sha = SHA256.Create())
                    if (BitConverter.ToString(sha.ComputeHash(file)).Replace("-", "") == expected) return;
            }
            throw new InvalidOperationException($"Missing or incompatible {path}. Run ./tools/build_tools.ps1 -WithFreeType");
        }

        private static void Check(int error)
        {
            if (error != 0) throw new InvalidDataException($"FreeType error 0x{error:X} loading Onest.ttf");
        }

        private static void SetSize(IntPtr face, uint size, int weight)
        {
            Check(FT_Set_Pixel_Sizes(face, 0, size));
            int axis = weight << 16;
            Check(FT_Set_Var_Design_Coordinates(face, 1, ref axis));
        }

        private static Slot Render(IntPtr face, char c)
        {
            const int LoadRender = 4;
            Check(FT_Load_Char(face, c, LoadRender));
            var slot = Marshal.PtrToStructure<Slot>(Marshal.PtrToStructure<Face>(face).Glyph);
            if (slot.PixelMode != 2 || slot.Width < 0 || slot.Pitch < slot.Width || slot.Rows < 0)
                throw new InvalidDataException($"Expected an 8-bit grayscale glyph for U+{(int)c:X4}");
            return slot;
        }

        private static void HintNumeroSign(IntPtr library, IntPtr face)
        {
            // Onest uses Cyrillic hinting for №. Without HarfBuzz the standalone
            // rasterizer treats it as an unclassified symbol. Each weight change
            // resets the script map, so set it before rendering the first glyph.
            int numero = FT_Get_Char_Index(face, '№');
            int cyrillic = FT_Get_Char_Index(face, 'Ж');
            if (numero == 0 || cyrillic == 0) throw new InvalidDataException("Missing Onest glyphs № or Ж");
            var scripts = new ScriptMap { Face = face };
            Check(FT_Property_Get(library, "autofitter", "glyph-to-script-map", ref scripts));
            Marshal.WriteInt16(scripts.Map, 2 * numero, Marshal.ReadInt16(scripts.Map, 2 * cyrillic));
        }

        private static byte[] Font(IntPtr library, IntPtr face, string chars, bool unicode)
        {
            using (var index = new MemoryStream())
            using (var writer = new BinaryWriter(index))
            using (var pixels = new MemoryStream())
            checked
            {
                if (unicode)
                {
                    writer.Write((ushort)chars.Length);
                    foreach (char c in chars) writer.Write((ushort)c);
                }
                foreach (var size in new[] { (10u, 590), (12u, 585), (15u, 670), (19u, 720) })
                {
                    SetSize(face, size.Item1, size.Item2);
                    if (unicode) HintNumeroSign(library, face);
                    foreach (char c in chars)
                    {
                        Slot g = Render(face, c);
                        int advance = (g.AdvanceX + 32) / 64;
                        // Keep the pen origin, advance and baseline inside the bitmap bounds.
                        int left = Math.Min(0, g.Left), top = Math.Min(0, -g.Top);
                        int width = Math.Max(advance, g.Left + g.Width) - left;
                        int height = Math.Max(0, g.Rows - g.Top) - top;
                        writer.Write((uint)pixels.Length);
                        writer.Write((byte)advance);
                        writer.Write((byte)width);
                        writer.Write((byte)height);
                        writer.Write((sbyte)left);
                        writer.Write((sbyte)top);
                        var data = new byte[width * height];
                        for (int y = 0; y < g.Rows; y++)
                            Marshal.Copy(g.Buffer + y * g.Pitch, data,
                                (y - g.Top - top) * width + g.Left - left, g.Width);
                        pixels.Write(data, 0, data.Length);
                    }
                }
                pixels.WriteTo(index);
                return index.ToArray();
            }
        }

        private static byte[] Icon(IntPtr face)
        {
            using (var image = new Bitmap(576, 320, PixelFormat.Format24bppRgb))
            using (var icon = new Bitmap(144, 80, PixelFormat.Format24bppRgb))
            using (var output = new MemoryStream())
            {
                using (var g = Graphics.FromImage(image))
                using (var road = new Pen(Color.FromArgb(0x24, 0x39, 0x51), 11))
                using (var mint = new SolidBrush(Color.FromArgb(0x63, 0xf0, 0xcf)))
                using (var blue = new SolidBrush(Color.FromArgb(0x3c, 0x8b, 0xff)))
                {
                    g.Clear(Color.FromArgb(0x14, 0x26, 0x3b));
                    for (int x = -400; x < 800; x += 127)
                    {
                        g.DrawLine(road, x, 0, x + 220, 320);
                        g.DrawLine(road, x, 0, x - 460, 320);
                    }
                    var tip = new Point(227, 49);
                    var center = new Point(137, 182);
                    var bottom = new Point(178, 272);
                    g.FillPolygon(mint, new[] { new Point(49, 193), tip, bottom, center });
                    g.FillPolygon(blue, new[] { center, tip, bottom });
                }
                SetSize(face, 133, 840);
                var metrics = Marshal.PtrToStructure<SizeMetrics>(Marshal.PtrToStructure<Face>(face).Size);
                int baseline = 154 + (metrics.Ascender + metrics.Descender + 64) / 128;
                int pen = 257;
                foreach (char c in "GPS")
                {
                    Slot glyph = Render(face, c);
                    using (var g = Graphics.FromImage(image))
                    using (var mask = new Bitmap(glyph.Width, glyph.Rows))
                    {
                        for (int y = 0; y < glyph.Rows; y++)
                            for (int x = 0; x < glyph.Width; x++)
                                mask.SetPixel(x, y, Color.FromArgb(Marshal.ReadByte(glyph.Buffer, y * glyph.Pitch + x), Color.White));
                        g.DrawImageUnscaled(mask, pen + glyph.Left, baseline - glyph.Top);
                    }
                    pen += (glyph.AdvanceX + 32) / 64;
                }
                using (var g = Graphics.FromImage(icon))
                using (var edges = new ImageAttributes())
                {
                    edges.SetWrapMode(WrapMode.TileFlipXY);
                    g.InterpolationMode = InterpolationMode.HighQualityBicubic;
                    g.PixelOffsetMode = PixelOffsetMode.Half;
                    g.DrawImage(image, new Rectangle(0, 0, icon.Width, icon.Height),
                        0, 0, image.Width, image.Height, GraphicsUnit.Pixel, edges);
                }
                icon.Save(output, ImageFormat.Png);
                return output.ToArray();
            }
        }

        internal static void Generate(string assetsDirectory, string outputDirectory)
        {
            CheckLibrary();
            byte[] data = File.ReadAllBytes(Path.Combine(assetsDirectory, "Onest.ttf"));
            Check(FT_Init_FreeType(out IntPtr library));
            var pinned = GCHandle.Alloc(data, GCHandleType.Pinned);
            try
            {
                Check(FT_New_Memory_Face(library, pinned.AddrOfPinnedObject(), data.Length, 0, out IntPtr face));
                try
                {
                    byte[] font = Font(library, face, Letters, false);
                    byte[] ui = Font(library, face, UiLetters, true);
                    byte[] icon = Icon(face);
                    Directory.CreateDirectory(outputDirectory);
                    File.WriteAllBytes(Path.Combine(outputDirectory, "font.bin"), font);
                    File.WriteAllBytes(Path.Combine(outputDirectory, "font_ui.bin"), ui);
                    File.WriteAllBytes(Path.Combine(outputDirectory, "icon.png"), icon);
                    Console.WriteLine($"Generated {Letters.Length} map and {UiLetters.Length} UI glyphs in four sizes and the PSP icon.");
                }
                finally { FT_Done_Face(face); }
            }
            finally
            {
                pinned.Free();
                FT_Done_FreeType(library);
            }
        }
    }
}
