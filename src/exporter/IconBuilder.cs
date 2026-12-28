using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;



namespace Exporter
{
    internal static class IconBuilder
    {
        static void Main(string[] args)
        {
            int[] sizes = { 16, 20, 24, 32, 40, 48, 64, 96, 128, 256 };
            var images = new List<byte[]>();
            using (var output = new BinaryWriter(File.Create(args[0])))
            {
                output.Write((short)0); output.Write((short)1); output.Write((short)sizes.Length);
                int offset = 6 + sizes.Length * 16;
                foreach (int d in sizes)
                {
                    using (var bitmap = new Bitmap(d, d))
                    using (var g = Graphics.FromImage(bitmap))
                    using (var data = new MemoryStream())
                    {
                        Art.Logo(g, 0, 0, d, true);
                        bitmap.Save(data, ImageFormat.Png);
                        byte[] bytes = data.ToArray(); images.Add(bytes);
                        output.Write((byte)d); output.Write((byte)d); output.Write((short)0);
                        output.Write((short)1); output.Write((short)32);
                        output.Write(bytes.Length); output.Write(offset); offset += bytes.Length;
                    }
                }
                foreach (var bytes in images) output.Write(bytes);
            }
        }

    }
}
