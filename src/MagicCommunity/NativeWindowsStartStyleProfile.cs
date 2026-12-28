using System.Buffers.Binary;
using System.IO;
using System.Reflection.PortableExecutable;
using System.Security.Cryptography;
using System.Text;

namespace MagicCommunity;

internal static class NativeWindowsStartStyleBuildProfile
{
    internal const string Protocol = "Magic.WindowsStartStyle/1";
    internal const string Export = "MagicWindowsStartStyleBuildProfile";
    internal const string SourceExport = "MagicWindowsStartStyleSourceCommit";
    internal static FileStream OpenVerified(string path, string hash, string role, string sourceCommit)
    {
        if (hash.Length != 64 || hash.Any(c => !Uri.IsHexDigit(c)) || (File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0)
            throw new InvalidDataException("Start style payload metadata differs.");
        var input = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read);
        try
        {
            if (!StringComparer.OrdinalIgnoreCase.Equals(Convert.ToHexString(SHA256.HashData(input)), hash))
                throw new InvalidDataException("Start style payload hash differs.");
            input.Position = 0; Verify(input, role, "production", sourceCommit); input.Position = 0; return input;
        }
        catch { input.Dispose(); throw; }
    }

    internal static string Verify(Stream stream, string role, string expectedProfile, string? expectedSourceCommit = null)
    {
        if (!stream.CanSeek || stream.Length is < 256 or > 268435456) throw new InvalidDataException("Start style PE size differs.");
        using var pe = new PEReader(stream, PEStreamOptions.LeaveOpen);
        var headers = pe.PEHeaders;
        if (headers.CoffHeader.Machine != Machine.Amd64 || headers.PEHeader?.Magic != PEMagic.PE32Plus)
            throw new InvalidDataException("Start style PE architecture differs.");
        var exports = headers.PEHeader.ExportTableDirectory;
        if (exports.RelativeVirtualAddress <= 0 || exports.Size < 40) throw new InvalidDataException("Start style PE exports absent.");
        byte[] Read(uint rva, int length, bool immutable = false)
        {
            if (length < 0 || length > 65536) throw new InvalidDataException("Start style PE read bound.");
            foreach (var section in headers.SectionHeaders)
            {
                long offset = (long)rva - section.VirtualAddress;
                if (offset < 0 || offset + length > section.SizeOfRawData) continue;
                if (immutable && (section.SectionCharacteristics & (SectionCharacteristics.MemWrite | SectionCharacteristics.MemExecute)) != 0)
                    throw new InvalidDataException("Start style profile export is not immutable data.");
                long position = section.PointerToRawData + offset;
                if (position < 0 || position + length > stream.Length) throw new InvalidDataException("Start style PE raw range.");
                stream.Position = position; var data = new byte[length]; stream.ReadExactly(data); return data;
            }
            throw new InvalidDataException("Start style PE RVA escaped raw sections.");
        }
        static uint U32(byte[] value, int at) => BinaryPrimitives.ReadUInt32LittleEndian(value.AsSpan(at, 4));
        string Name(uint rva)
        {
            var text = new List<byte>();
            for (uint i = 0; i < 128; i++) { byte b = Read(checked(rva + i), 1)[0]; if (b == 0) return Encoding.ASCII.GetString(text.ToArray()); text.Add(b); }
            throw new InvalidDataException("Start style export name bound.");
        }
        var directory = Read((uint)exports.RelativeVirtualAddress, 40);
        uint functions = U32(directory, 20), names = U32(directory, 24);
        if (functions is 0 or > 256 || names is 0 or > 256) throw new InvalidDataException("Start style export count bound.");
        uint profileRva = 0, sourceRva = 0;
        for (uint i = 0; i < names; i++)
        {
            uint nameRva = U32(Read(checked(U32(directory, 32) + i * 4), 4), 0);
            string name = Name(nameRva);
            if (name != Export && name != SourceExport) continue;
            ushort ordinal = BinaryPrimitives.ReadUInt16LittleEndian(Read(checked(U32(directory, 36) + i * 2), 2));
            if (ordinal >= functions || (name == Export ? profileRva : sourceRva) != 0) throw new InvalidDataException("Start style export ordinal differs.");
            uint rva = U32(Read(checked(U32(directory, 28) + ordinal * 4u), 4), 0);
            if (name == Export) profileRva = rva; else sourceRva = rva;
        }
        bool Forwarded(uint rva) => rva >= exports.RelativeVirtualAddress && (ulong)rva < (ulong)exports.RelativeVirtualAddress + (uint)exports.Size;
        if (profileRva == 0 || sourceRva == 0 || Forwarded(profileRva) || Forwarded(sourceRva))
            throw new InvalidDataException("Start style data export is missing or forwarded.");
        // wchar_t[41] in the Win64 contract: exactly forty UTF-16LE lower hex
        // code units followed by NUL, never a substring or an ANSI char array.
        byte[] source = Read(sourceRva, 82, immutable: true);
        string sourceCommit = Encoding.Unicode.GetString(source, 0, 80);
        if (source[80] != 0 || source[81] != 0 || sourceCommit.Any(c => c is not (>= '0' and <= '9' or >= 'a' and <= 'f')) ||
            expectedSourceCommit is not null && expectedSourceCommit != sourceCommit)
            throw new InvalidDataException("Start style source export differs from the deployment member.");
        byte[] profile = Read(profileRva, 120, immutable: true);
        static string Field(byte[] p, int offset, int length)
        {
            var bytes = p.AsSpan(offset, length); int end = bytes.IndexOf((byte)0);
            if (end < 0 || bytes[(end + 1)..].IndexOfAnyExcept((byte)0) >= 0) throw new InvalidDataException("Start style profile string differs.");
            return Encoding.ASCII.GetString(bytes[..end]);
        }
        bool production = expectedProfile == "production";
        if (expectedProfile is not ("production" or "owned-fixture") ||
            Field(profile, 0, 32) != "MAGIC_START_STYLE_PROFILE_V1" || U32(profile, 32) != 120 || U32(profile, 36) != 1 ||
            Field(profile, 40, 32) != Protocol || Field(profile, 72, 16) != expectedProfile || Field(profile, 88, 16) != role ||
            U32(profile, 104) != (production ? 0u : 1u) || U32(profile, 108) != (production ? 1u : 0u) ||
            U32(profile, 112) != 1 || U32(profile, 116) != 0)
            throw new InvalidDataException("Start style build profile or target policy differs.");
        return sourceCommit;
    }
}
