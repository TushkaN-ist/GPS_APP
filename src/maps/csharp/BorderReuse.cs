using System.Buffers.Binary;
using System.Text;

namespace Maps;

internal static partial class BorderGraph
{
    // A reference installation must itself be consistent. A region can
    // retain its compressed length and node offsets after a change of costs.
    // Compare its actual profiles once per batch, across option masks.
    sealed class ReuseSource(string links)
    {
        public readonly string Links=Path.GetFullPath(links);
        readonly System.Collections.Concurrent.ConcurrentDictionary<(string,string),Lazy<bool>> checkedFiles=new();

        static bool EqualBytes(string a,string b)
        {
            if (!File.Exists(a) || !File.Exists(b)) return false;
            using var left=File.OpenRead(a);
            using var right=File.OpenRead(b);
            if (left.Length!=right.Length) return false;
            byte[] x=new byte[65536], y=new byte[65536];
            int n;
            while ((n=left.Read(x))!=0)
            {
                right.ReadExactly(y.AsSpan(0,n));
                if (!x.AsSpan(0,n).SequenceEqual(y.AsSpan(0,n))) return false;
            }
            return true;
        }

        bool Equal(string a,string b) =>
            checkedFiles.GetOrAdd((a,b),paths=>new Lazy<bool>(()=>EqualBytes(paths.Item1,paths.Item2))).Value;

        public bool SameProfile(Region r,int mode,bool winter,int flags)
        {
            string dir=r.Id=="m5" ? Path.Combine(Links,"m5") : Path.Combine(Links,"..","maps",r.Id);
            if (!File.Exists(Path.Combine(dir,"map.bin"))) return false;
            var old=ReadRegion(dir);
            old.SelectProfile(mode,winter);
            if (!Equal(old.RoadFile,r.RoadFile)) return false;
            string Options(string road) => Path.Combine(Path.GetDirectoryName(road),$"opt{mode}.bin");
            return flags==0 || Equal(Options(old.RoadFile),Options(r.RoadFile));
        }
    }

    // The first 24 bytes and index use the PSP's BDR1/BDR2 format.
    // Labels and matrix slots use LOCAL port numbers, so moving a complete
    // section is safe even if the global network / peer ordering changes.
    sealed class ReuseIndex : IDisposable
    {
        readonly FileStream stream;
        readonly Dictionary<string,int> rows = new(StringComparer.Ordinal);
        readonly byte[] index;
        readonly int portStart, totalPorts;
        int Word(int i) => BinaryPrimitives.ReadInt32LittleEndian(index.AsSpan(i));
        double Double(int i) => BinaryPrimitives.ReadDoubleLittleEndian(index.AsSpan(i));

        public ReuseIndex(string path,int mode,bool winter,int flags)
        {
            stream=File.OpenRead(path);
            try
            {
                using var input=new BinaryReader(stream,Encoding.UTF8,true);
                string magic=Encoding.ASCII.GetString(input.ReadBytes(4));
                if (magic is not ("BDR1" or "BDR2") || input.ReadInt32()!=mode)
                    throw new InvalidDataException($"Invalid reference index: {path}");
                int count=input.ReadInt32();
                totalPorts=input.ReadInt32();
                if (count is <1 or >MaxRegions || totalPorts is <1 or >MaxPorts || input.ReadInt32()!=stream.Length)
                    throw new InvalidDataException($"Invalid reference dimensions: {path}");
                uint crc=input.ReadUInt32();
                portStart=count*RegionSize;
                int bytes=portStart+totalPorts*PortSize;
                if (magic=="BDR2")
                {
                    stream.Position=HeaderSize+bytes;
                    int sails=input.ReadInt32();
                    if (sails is <1 or >256) throw new InvalidDataException($"Invalid ferry table: {path}");
                    bytes+=4+sails*32;
                    stream.Position=HeaderSize;
                }
                index=new byte[bytes];
                stream.ReadExactly(index);
                if (Crc32(index)!=crc) throw new InvalidDataException($"Corrupt reference index: {path}");
                for (int i=0;i<portStart;i+=RegionSize)
                {
                    if (Word(i+92)!=((flags<<1)|(winter?1:0))) throw new InvalidDataException($"Wrong profile: {path}");
                    rows.Add(Encoding.ASCII.GetString(index,i,32).TrimEnd('\0'),i);
                }
            }
            catch { stream.Dispose(); throw; }
        }

        public bool CopyRegion(BinaryWriter writer,Region r,ReuseSource source,int mode,bool winter,int flags)
        {
            if (!rows.TryGetValue(r.Id,out int i) || r.Grid!=new Projection(Double(i+32),Double(i+40),Double(i+48)) ||
                r.RoadBytes!=Word(i+56) || r.VertexBegin!=Word(i+60) || r.Ports.Count!=Word(i+68)) return false;
            int first=Word(i+64), n=r.Ports.Count;
            if (first<0 || first>totalPorts-n) throw new InvalidDataException("Invalid reference ports");
            for (int j=0;j<n;j++)
            {
                int p=portStart+(first+j)*PortSize;
                if (Word(p)!=r.Ports[j].Node || (Word(p+4),Word(p+8))!=r.Ports[j].Point) return false;
            }
            if (!source.SameProfile(r,mode,winter,flags)) return false;
            int start=Word(i+72),forward=Word(i+76),nf=Word(i+80),backward=Word(i+84),nb=Word(i+88);
            long end=backward+12L*nb;
            if (start<HeaderSize+index.Length || forward!=start+8L*n*n || nf<0 || nb<0 ||
                backward!=forward+12L*nf || end>stream.Length) throw new InvalidDataException("Invalid reference section");
            r.Matrix=Offset(writer);
            r.Forward=checked(r.Matrix+(forward-start));
            r.NForward=nf;
            r.Backward=checked(r.Matrix+(backward-start));
            r.NBackward=nb;
            stream.Position=start;
            byte[] buffer=System.Buffers.ArrayPool<byte>.Shared.Rent(128*1024);
            try
            {
                for (long left=end-start;left>0;)
                {
                    int size=(int)Math.Min(left,buffer.Length);
                    stream.ReadExactly(buffer.AsSpan(0,size));
                    writer.Write(buffer,0,size);
                    left-=size;
                }
            }
            finally { System.Buffers.ArrayPool<byte>.Shared.Return(buffer); }
            return true;
        }

        public void Dispose() => stream.Dispose();
    }
}
