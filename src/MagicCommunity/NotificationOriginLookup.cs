using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Xml;

namespace MagicCommunity;

// Optional display hint for an already authorized notification. Never use it
// as an activation target or a substitute for the listener's identity.
internal static class NotificationOriginLookup
{
    internal static string? TryGetScheme(uint id, long createdFileTime)
    {
        var local = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
        if (!Path.IsPathFullyQualified(local)) return null;
        return Read(Path.Combine(local, "Microsoft", "Windows", "Notifications", "wpndatabase.db"), id, createdFileTime);
    }

    // Return only the opening tag across the SQLite boundary. Work in bytes
    // so a large or malformed body is never decoded as part of this lookup.
    private const string Query = """
        WITH matches AS (
          SELECT Payload, ExpiryTime FROM Notification
          WHERE Id=?1 AND ArrivalTime=?2 AND Type='toast' COLLATE NOCASE
          LIMIT 2
        ), prefixes AS (
          SELECT CASE WHEN length(CAST(Payload AS blob)) BETWEEN 1 AND 65536
                 THEN substr(CAST(Payload AS blob),1,8192) END AS p, ExpiryTime FROM matches
        ), tags AS (
          SELECT CASE WHEN substr(p,1,6)=CAST('<?xml ' AS blob) AND instr(p,x'3F3E')=instr(p,x'3E')-1
                      THEN substr(p,instr(p,x'3E')+1) ELSE p END AS t, ExpiryTime FROM prefixes
        )
        SELECT substr(t,1,instr(t,x'3E')), ExpiryTime FROM tags
        """;

    private static string? Read(string path, uint id, long created)
    {
        if (created <= 0 || created > DateTime.UtcNow.ToFileTimeUtc()) return null;
        nint db = 0, statement = 0;
        int remaining = 100;
        Progress budget = _ => --remaining <= 0 ? 1 : 0;
        try
        {
            const int readOnly = 1, row = 100, done = 101;
            if (sqlite3_open_v2(path, out db, readOnly, 0) != 0) return null;
            // Fresh connection, default busy handler returns immediately.
            sqlite3_progress_handler(db, 100, budget, 0);
            if (sqlite3_prepare16_v2(db, Query, -1, out statement, 0) != 0 ||
                sqlite3_bind_int64(statement, 1, id) != 0 ||
                sqlite3_bind_int64(statement, 2, created) != 0 ||
                sqlite3_step(statement) != row) return null;
            if (sqlite3_column_type(statement, 1) != 5) // SQLITE_NULL
            {
                if (sqlite3_column_type(statement, 1) != 1) return null;
                long expiry = sqlite3_column_int64(statement, 1);
                if (expiry != 0 && expiry <= DateTime.UtcNow.ToFileTimeUtc()) return null;
            }
            var data = sqlite3_column_blob(statement, 0);
            int count = sqlite3_column_bytes(statement, 0);
            if (data == 0 || count is <= 0 or > 8192) return null;
            byte[] header = new byte[count];
            Marshal.Copy(data, header, 0, count);
            if (sqlite3_step(statement) != done) return null;
            return Scheme(new UTF8Encoding(false, true).GetString(header).TrimStart('\uFEFF'));
        }
        catch (Exception ex) when (ex is not OutOfMemoryException) { return null; }
        finally
        {
            if (statement != 0) sqlite3_finalize(statement);
            if (db != 0) sqlite3_close(db);
            GC.KeepAlive(budget);
        }
    }

    private static string? Scheme(string header)
    {
        using var reader = XmlReader.Create(new StringReader(header), new XmlReaderSettings
        {
            DtdProcessing = DtdProcessing.Prohibit, XmlResolver = null, MaxCharactersInDocument = 8192
        });
        if (reader.MoveToContent() != XmlNodeType.Element || reader.Depth != 0 ||
            reader.Name != "toast" || reader.NamespaceURI.Length != 0) return null;
        string? launch = reader.GetAttribute("launch");
        if (launch == null) return null;
        // Some desktop senders wrap the primary URI in a leading action=.
        // Do not scan nested links, decode arbitrary parameters or pick between actions.
        if (launch.StartsWith("action=", StringComparison.OrdinalIgnoreCase))
        {
            if (launch.Contains("&action=", StringComparison.OrdinalIgnoreCase)) return null;
            launch = launch[7..];
        }
        int split = launch.IndexOf(':');
        if (split is < 2 or > 64 || split == launch.Length - 1 || !Uri.CheckSchemeName(launch[..split])) return null;
        string scheme = launch[..split].ToLowerInvariant();
        if (scheme.StartsWith("ms-", StringComparison.Ordinal) || scheme is
            "http" or "https" or "file" or "ftp" or "mailto" or "tel" or "sms" or "data" or
            "javascript" or "shell" or "about" or "blob" or "urn" or "news" or "windows" or "sftp" or "ftps" or "mailto+ssl" or "geo" or "sip" or "ws" or "wss") return null;
        return scheme;
    }

    private delegate int Progress(nint context);
    private const string Sqlite = "winsqlite3.dll";
    [DllImport(Sqlite)] private static extern int sqlite3_open_v2([MarshalAs(UnmanagedType.LPUTF8Str)] string path, out nint db, int flags, nint vfs);
    [DllImport(Sqlite)] private static extern int sqlite3_prepare16_v2(nint db, [MarshalAs(UnmanagedType.LPWStr)] string sql, int length, out nint stmt, nint tail);
    [DllImport(Sqlite)] private static extern void sqlite3_progress_handler(nint db, int interval, Progress callback, nint context);
    [DllImport(Sqlite)] private static extern int sqlite3_bind_int64(nint stmt, int index, long value);
    [DllImport(Sqlite)] private static extern int sqlite3_step(nint stmt);
    [DllImport(Sqlite)] private static extern int sqlite3_column_type(nint stmt, int column);
    [DllImport(Sqlite)] private static extern long sqlite3_column_int64(nint stmt, int column);
    [DllImport(Sqlite)] private static extern nint sqlite3_column_blob(nint stmt, int column);
    [DllImport(Sqlite)] private static extern int sqlite3_column_bytes(nint stmt, int column);
    [DllImport(Sqlite)] private static extern int sqlite3_finalize(nint stmt);
    [DllImport(Sqlite)] private static extern int sqlite3_close(nint db);
}
