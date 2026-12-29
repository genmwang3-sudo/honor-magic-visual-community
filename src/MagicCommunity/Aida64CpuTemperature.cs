using System.Globalization;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.IO.MemoryMappedFiles;
using System.Text;
using System.Xml;

namespace MagicCommunity;

internal readonly record struct TemperatureReading(double? Value, string Source, string Status);

// A consumer of an already enabled, session-local AIDA64 external-applications
// export. Never create its mapping, start a publisher, or keep it alive between
// samples. The documented values are Celsius regardless of AIDA64's UI units.
internal sealed class Aida64CpuTemperature(string mappingName = "AIDA64_SensorValues", Func<bool>? publisherRunning = null)
{
    internal const int MaximumBytes = 128 * 1024;
    internal const string Source = "AIDA64";

    internal TemperatureReading Read()
    {
        try
        {
            using var mapping = MemoryMappedFile.OpenExisting(mappingName, MemoryMappedFileRights.Read);
            // Another consumer can keep an abandoned mapping alive. Do not
            // call its bytes current after the same-session publisher exits.
            if (!(publisherRunning ?? HasRunningPublisher)()) return Missing("not-running");
            using var view = mapping.CreateViewAccessor(0, 0, MemoryMappedFileAccess.Read);
            int count = (int)Math.Min(view.Capacity, MaximumBytes);
            if (count <= 0) return Missing("invalid");
            var first = new byte[count];
            var second = new byte[count];
            if (view.ReadArray(0, first, 0, count) != count) return Missing("unreadable");
            int end = Array.IndexOf(first, (byte)0);
            if (end < 0) return Missing("invalid");
            if (view.ReadArray(0, second, 0, count) != count ||
                !first.AsSpan(0, end + 1).SequenceEqual(second.AsSpan(0, end + 1)))
                return Missing("updating");
            // The protocol's id/value fields are ASCII; labels are ignored.
            // Latin1 preserves those bytes without assuming a machine code page.
            return Parse(Encoding.Latin1.GetString(first, 0, end));
        }
        catch (FileNotFoundException) { return Missing("not-shared"); }
        catch (UnauthorizedAccessException) { return Missing("unreadable"); }
        catch (IOException) { return Missing("unreadable"); }
        catch (Win32Exception) { return Missing("unreadable"); }
    }

    private static bool HasRunningPublisher()
    {
        var candidates = Process.GetProcessesByName("aida64");
        try
        {
            using var current = Process.GetCurrentProcess();
            int session = current.SessionId;
            foreach (var process in candidates)
                try { if (!process.HasExited && process.SessionId == session) return true; }
                catch (InvalidOperationException) { } // Exited during the query.
            return false;
        }
        finally { foreach (var process in candidates) process.Dispose(); }
    }

    internal static bool IsPackageId(string id) =>
        id is "TCPUPKG" or "TCPU1PKG" or "TCPU2PKG" or "TCPU3PKG" or "TCPU4PKG";

    internal static TemperatureReading Parse(string fragment)
    {
        if (fragment.Length > MaximumBytes) return Missing("invalid");
        try
        {
            var settings = new XmlReaderSettings {
                ConformanceLevel = ConformanceLevel.Fragment,
                DtdProcessing = DtdProcessing.Prohibit,
                XmlResolver = null,
                MaxCharactersInDocument = MaximumBytes,
                IgnoreComments = true,
                IgnoreProcessingInstructions = true
            };
            using var reader = XmlReader.Create(new StringReader(fragment), settings);
            string category = "", field = "", id = "", value = "";
            bool hasId = false, hasValue = false, invalidPackage = false;
            int records = 0;
            double? highest = null;
            var packages = new HashSet<string>(StringComparer.Ordinal);
            while (reader.Read())
            {
                if (reader.Depth > 2) return Missing("invalid");
                if (reader.NodeType == XmlNodeType.Element)
                {
                    if (reader.Depth == 0)
                    {
                        if (++records > 4096) return Missing("invalid");
                        category = reader.NamespaceURI.Length == 0 ? reader.Name : "";
                        field = id = value = ""; hasId = hasValue = false;
                    }
                    else if (reader.Depth == 1)
                    {
                        // System/media values may be long text. Only a temp
                        // record's id/value participates in CPU selection.
                        field = category == "temp" && reader.NamespaceURI.Length == 0 ? reader.Name : "";
                        if (field == "id") { if (hasId) return Missing("invalid"); hasId = true; }
                        if (field == "value") { if (hasValue) return Missing("invalid"); hasValue = true; }
                        if (reader.IsEmptyElement) field = "";
                    }
                }
                else if (reader.NodeType is XmlNodeType.Text or XmlNodeType.CDATA)
                {
                    if (reader.Depth != 2 && !string.IsNullOrWhiteSpace(reader.Value)) return Missing("invalid");
                    if (field == "id") { id += reader.Value; if (id.Length > 64) return Missing("invalid"); }
                    if (field == "value") { value += reader.Value; if (value.Length > 32) return Missing("invalid"); }
                }
                else if (reader.NodeType == XmlNodeType.EndElement)
                {
                    if (reader.Depth == 1) field = "";
                    if (reader.Depth == 0 && category == "temp" && IsPackageId(id.Trim()))
                    {
                        if (!packages.Add(id.Trim())) return Missing("invalid");
                        if (double.TryParse(value.Trim(), NumberStyles.AllowLeadingSign | NumberStyles.AllowDecimalPoint,
                            CultureInfo.InvariantCulture, out double celsius) && double.IsFinite(celsius) && celsius is > 0 and <= 150)
                            highest = highest.HasValue ? Math.Max(highest.Value, celsius) : celsius;
                        else invalidPackage = true;
                    }
                }
            }
            return highest.HasValue ? new(highest, Source, "ready") : Missing(invalidPackage ? "invalid" : "no-package");
        }
        catch (XmlException) { return Missing("invalid"); }
    }

    private static TemperatureReading Missing(string status) => new(null, Source, status);
}
