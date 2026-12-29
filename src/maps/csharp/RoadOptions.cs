using System.Buffers.Binary;
using System.IO.Compression;

namespace Maps;

// Sparse directed edits over the original MCZ2 hierarchy. One bitmap bit
// selects a particular combination of metric, toll and surface exclusions.
internal sealed class RoadOptions : IDisposable
{
    readonly FileStream file;
    readonly uint[] offsets;
    readonly int start, end;
    readonly Dictionary<int,byte[]> cache=[];
    // Keep a conservative set of profiles with exactly the same edits on
    // every visited edge. Bit zero denotes MCZ2 without OPT1 and is separate.
    public int EquivalentMasks { get; private set; } = 0xfe;
    public RoadOptions(string path, int mode, int bytes, int packedBytes, int expectedVertexBegin=0)
    {
        file=File.OpenRead(path);
        try
        {
            using var r=new BinaryReader(file,System.Text.Encoding.UTF8,true);
            if(!r.ReadBytes(4).AsSpan().SequenceEqual("OPT1"u8)||r.ReadInt32()!=1||r.ReadInt32()!=mode||
               r.ReadInt32()!=bytes||r.ReadInt32()!=packedBytes) throw new InvalidDataException("Mismatched road options "+path);
            start=r.ReadInt32(); end=bytes;
            if (expectedVertexBegin!=0 && start!=expectedVertexBegin)
                throw new InvalidDataException("Mismatched OPT1 vertex offset "+path);
            int size=r.ReadInt32(),n=r.ReadInt32();
            if(start<32||start>=end||size!=file.Length||n!=(end-start+4095L)/4096)
                throw new InvalidDataException("Invalid OPT1 size");
            offsets=new uint[n+1];
            for(int i=0;i<=n;i++)
            {
                uint offset=offsets[i]=r.ReadUInt32();
                if (offset>size || (i==0 ? offset!=32+4*(n+1) : offset<offsets[i-1] || offset-offsets[i-1]>32832))
                    throw new InvalidDataException("Invalid OPT1 index");
            }
            if(offsets[n]!=size) throw new InvalidDataException("Invalid OPT1 end");
        }
        catch {file.Dispose();throw;}
    }
    public void Dispose()=>file.Dispose();

    byte[] Read(int block)
    {
        if(cache.TryGetValue(block,out var data))return data;
        int n=(int)(offsets[block+1]-offsets[block]);
        if(n==0)return [];
        file.Position=offsets[block];
        byte[] raw=new byte[n];
        file.ReadExactly(raw);
        using var z=new ZLibStream(new MemoryStream(raw),CompressionMode.Decompress);
        using var dst=new MemoryStream();
        byte[] buffer=new byte[2048];
        while((n=z.Read(buffer))>0)
        {
            if(dst.Length+n>32768)throw new InvalidDataException("Overlong OPT1 page");
            dst.Write(buffer,0,n);
        }
        return cache[block]=dst.ToArray();
    }
    public IEnumerable<(int To,uint Weight,int Via)> Edges(int vertex,bool reverse,int flags,
        (int To,uint Weight,int Via)[] original)
    {
        if(vertex<start||vertex>=end||flags is <1 or >7) throw new InvalidDataException("Invalid option request");
        byte[] data=Read((vertex-start)>>12);
        int key=((vertex-start)&4095)/2+(reverse?1:0);
        for(int p=0;p<data.Length;)
        {
            int id=BinaryPrimitives.ReadUInt16LittleEndian(data.AsSpan(p));
            int stop=p+4+BinaryPrimitives.ReadUInt16LittleEndian(data.AsSpan(p+2));
            if(stop>data.Length)throw new InvalidDataException("Truncated OPT1 record");
            if(id!=key){p=stop;continue;}
            p+=4;
            int Bits()
            {
                if(p>=stop) throw new InvalidDataException("Truncated OPT1 mask");
                return data[p++];
            }
            uint Number()
            {
                uint result=0;
                for(int s=0;s<32;s+=7)
                {
                    uint b=(uint)Bits();
                    if(s==28&&b>15)break;
                    result|=(b&127)<<s;
                    if(b<128)return result;
                }
                throw new InvalidDataException("Invalid OPT1 varint");
            }
            var edges=new List<(int To,uint Weight,int Via)>(original);
            while(p<stop)
            {
                int code=checked((int)Number());
                int mask=(code&1)==0 ? 0xfe : Bits();
                bool active=(mask&(1<<flags))!=0;
                EquivalentMasks &= active ? mask : ~mask;
                int index=(code>>2)-1;
                if(index>=original.Length)throw new InvalidDataException("Invalid OPT1 arc");
                var a=index<0 ? (To:(int)Number(),Weight:Number(),Via:(int)Number()) : original[index];
                if((code&2)!=0)
                {
                    uint length=Number();
                    if(active) EquivalentMasks &= (flags&1)!=0 ? 0xaa : 0x54;
                    if((flags&1)!=0)a.Weight=length;
                }
                if(a.To<start||a.To>=end||a.Via!=0&&(a.Via<start||a.Via>=end)||a.Weight==0)
                    throw new InvalidDataException("Invalid OPT1 target");
                if(index<0){if(active)edges.Add(a);}
                else edges[index]=active?a:default;
            }
            return edges.Where(a=>a.Weight!=0);
        }
        return original;
    }
}
