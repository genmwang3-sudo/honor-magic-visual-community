using System.Buffers.Binary;
using System.IO;
using System.IO.Compression;

namespace MagicCommunity;

// Bounded menu-transport encoder. No WPF object, native handle or persistent
// image cache; larger artwork keeps the existing Windows/WPF conversion path.
internal static class NativeMenuPng
{
    internal const int MaximumEdge=64;
    private static readonly uint[] Crc=BuildCrc();
    internal static string Encode(byte[] pixels,int width,int height)=>Encode(pixels,width,height,true);
    internal static string EncodeBgra(ReadOnlySpan<byte> pixels,int width,int height)=>Encode(pixels,width,height,false);
    private static string Encode(ReadOnlySpan<byte> pixels,int width,int height,bool premultiplied)
    {
        if(width is <1 or >MaximumEdge||height is <1 or >MaximumEdge||pixels.Length!=width*height*4)
            throw new ArgumentException("Small menu bitmap bounds are invalid.");
        using var compressed=new MemoryStream();
        using(var zip=new ZLibStream(compressed,premultiplied?CompressionLevel.Fastest:CompressionLevel.Optimal,leaveOpen:true))
        {
            Span<byte> row=stackalloc byte[1+width*4];row[0]=0; // PNG filter 0; top-down BGRA/PBGRA.
            for(int y=0;y<height;y++)
            {
                for(int x=0;x<width;x++)
                {
                    int from=(y*width+x)*4,to=1+x*4;byte alpha=pixels[from+3];
                    row[to]=Channel(pixels[from+2],alpha,premultiplied);row[to+1]=Channel(pixels[from+1],alpha,premultiplied);
                    row[to+2]=Channel(pixels[from],alpha,premultiplied);row[to+3]=alpha;
                }
                zip.Write(row);
            }
        }
        using var output=new MemoryStream();output.Write(new byte[]{137,80,78,71,13,10,26,10});
        Span<byte> header=stackalloc byte[13];header.Clear();
        BinaryPrimitives.WriteUInt32BigEndian(header,(uint)width);BinaryPrimitives.WriteUInt32BigEndian(header[4..],(uint)height);
        header[8]=8;header[9]=6;Chunk(output,"IHDR"u8,header);
        Span<byte> density=stackalloc byte[9];density.Clear();
        BinaryPrimitives.WriteUInt32BigEndian(density,3780);BinaryPrimitives.WriteUInt32BigEndian(density[4..],3780);density[8]=1;
        Chunk(output,"pHYs"u8,density); // Existing transport always uses 96 DPI.
        Chunk(output,"IDAT"u8,compressed.GetBuffer().AsSpan(0,checked((int)compressed.Length)));
        Chunk(output,"IEND"u8,ReadOnlySpan<byte>.Empty);
        return PngUri(output);
    }
    internal static string PngUri(MemoryStream stream)
    {
        const string prefix="data:image/png;base64,";
        if(!stream.TryGetBuffer(out var bytes)) bytes=new ArraySegment<byte>(stream.ToArray());
        return string.Create(checked(prefix.Length+4*((bytes.Count+2)/3)),bytes,static (chars,png)=>{
            prefix.AsSpan().CopyTo(chars);
            if(!Convert.TryToBase64Chars(png.AsSpan(),chars[prefix.Length..],out int n)||n!=chars.Length-prefix.Length)
                throw new InvalidDataException("Invalid PNG transport length.");
        });
    }

    private static byte Straight(byte value,byte alpha)=>alpha==0?(byte)0:(byte)Math.Min(255,(value*255+alpha/2)/alpha);
    private static byte Channel(byte value,byte alpha,bool premultiplied)=>premultiplied?Straight(value,alpha):alpha==0?(byte)0:value;
    private static void Chunk(Stream output,ReadOnlySpan<byte> type,ReadOnlySpan<byte> data)
    {
        Span<byte> number=stackalloc byte[4];BinaryPrimitives.WriteUInt32BigEndian(number,(uint)data.Length);
        output.Write(number);output.Write(type);output.Write(data);
        uint crc=uint.MaxValue;foreach(byte value in type)crc=Crc[(crc^value)&255]^(crc>>8);
        foreach(byte value in data)crc=Crc[(crc^value)&255]^(crc>>8);
        BinaryPrimitives.WriteUInt32BigEndian(number,~crc);output.Write(number);
    }
    private static uint[] BuildCrc()
    {
        var values=new uint[256];for(uint i=0;i<values.Length;i++){uint value=i;for(int bit=0;bit<8;bit++)value=(value&1)==0?value>>1:(value>>1)^0xedb88320u;values[i]=value;}return values;
    }
}
