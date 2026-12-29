using System.IO;
using System.Runtime.InteropServices;

namespace MagicCommunity;

internal sealed record IndexedStartItem(string Path, string Name, string Category);

internal static class WindowsStartSearch
{
    internal const int Limit = 40;
    private static readonly Guid SearchManagerClass = new("7D096C5F-AC08-4F1F-BEB7-5C22C517CE39");

    internal static IndexedStartItem[] Read(string query, CancellationToken cancellationToken)
    {
        cancellationToken.ThrowIfCancellationRequested();
        object? manager = null, catalog = null, helper = null, connection = null, cursor = null;
        try
        {
            manager = Activator.CreateInstance(Type.GetTypeFromCLSID(SearchManagerClass, throwOnError: true)!)!;
            ((ISearchManager)manager).GetCatalog("SystemIndex", out var selectedCatalog);
            catalog = selectedCatalog;
            selectedCatalog.GetQueryHelper(out var index);
            helper = index;
            index.SetSyntax(1);       // SEARCH_ADVANCED_QUERY_SYNTAX
            index.SetTermExpansion(1); // SEARCH_TERM_PREFIX_ALL
            index.SetColumns("System.ItemPathDisplay, System.ItemNameDisplay, System.ItemType");
            index.SetWhere("AND scope='file:'");
            index.SetOrder("System.Search.Rank DESC");
            index.SetMaxResults(Limit);
            index.GetConnectionString(out var connect);
            string provider = ReadString(connect);
            index.GenerateSql(query, out var generated);
            string sql = ReadString(generated);
            cancellationToken.ThrowIfCancellationRequested();

            connection = Activator.CreateInstance(Type.GetTypeFromProgID("ADODB.Connection", throwOnError: true)!)!;
            dynamic database = connection;
            database.ConnectionTimeout = 2;
            database.CommandTimeout = 2;
            database.Open(provider);
            cursor = database.Execute(sql);
            dynamic records = cursor;
            if (records.EOF) return [];
            if (records.GetRows(Limit) is not Array rows || rows.Rank != 2 || rows.GetLength(0) != 3) return [];

            var result = new List<IndexedStartItem>();
            var paths = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            int field = rows.GetLowerBound(0);
            for (int item = rows.GetLowerBound(1); item <= rows.GetUpperBound(1); item++)
            {
                cancellationToken.ThrowIfCancellationRequested();
                if (rows.GetValue(field, item) is not string path || !IsLocalPath(path) || !paths.Add(path)) continue;
                string type = rows.GetValue(field + 2, item) as string ?? "";
                string name = rows.GetValue(field + 1, item) as string ?? Path.GetFileName(path);
                if (name.Length != 0) result.Add(new(path, name, Category(type)));
            }
            return result.ToArray();
        }
        finally
        {
            Close(cursor);
            Close(connection);
            Release(helper); Release(catalog); Release(manager);
        }
    }

    internal static bool IsLocalPath(string path) => path is { Length: >= 4 and <= 1024 }
        && char.IsAsciiLetter(path[0]) && path[1] == ':' && path[2] == '\\' && !path.Any(char.IsControl);

    internal static string Category(string itemType) => itemType.ToLowerInvariant() switch
    {
        "directory" or "folder" => "folders",
        ".jpg" or ".jpeg" or ".gif" or ".png" or ".webp" or ".bmp" or ".tif" or ".tiff" or ".ico" or ".heic" or ".avif" or ".raw" => "photos",
        _ => "files",
    };

    private static string ReadString(IntPtr pointer)
    {
        try { return Marshal.PtrToStringUni(pointer) ?? ""; }
        finally { Marshal.FreeCoTaskMem(pointer); }
    }

    private static void Close(object? value)
    {
        if (value is null) return;
        try { ((dynamic)value).Close(); }
        catch (Exception error) when (error is not OutOfMemoryException) { /* A partially opened provider can reject Close. */ }
        finally { Release(value); }
    }

    private static void Release(object? value)
    {
        if (value is not null && Marshal.IsComObject(value)) Marshal.ReleaseComObject(value);
    }

    // Methods are in the order specified by SearchAPI.h. Only the methods
    // used by the read-only query path expose marshalled arguments here.
    [ComImport, Guid("AB310581-AC80-11D1-8DF3-00C04FB6EF69"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface ISearchManager
    {
        void GetIndexerVersionStr();
        void GetIndexerVersion();
        void GetParameter();
        void SetParameter();
        void GetProxyName();
        void GetBypassList();
        void SetProxy();
        void GetCatalog([MarshalAs(UnmanagedType.LPWStr)] string catalog, out ISearchCatalog result);
    }

    [ComImport, Guid("AB310581-AC80-11D1-8DF3-00C04FB6EF50"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface ISearchCatalog
    {
        void GetName();
        void GetParameter();
        void SetParameter();
        void GetStatus();
        void Reset();
        void Reindex();
        void ReindexMatchingURLs();
        void ReindexSearchRoot();
        void SetConnectTimeout();
        void GetConnectTimeout();
        void SetDataTimeout();
        void GetDataTimeout();
        void NumberOfItems();
        void NumberOfItemsToIndex();
        void URLBeingIndexed();
        void GetURLIndexingState();
        void GetPersistentItemsChangedSink();
        void RegisterViewForNotification();
        void GetItemsChangedSink();
        void UnregisterViewForNotification();
        void SetExtensionClusion();
        void EnumerateExcludedExtensions();
        void GetQueryHelper(out ISearchQueryHelper helper);
    }

    [ComImport, Guid("AB310581-AC80-11D1-8DF3-00C04FB6EF63"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface ISearchQueryHelper
    {
        void GetConnectionString(out IntPtr value);
        void SetContentLocale();
        void GetContentLocale();
        void SetKeywordLocale();
        void GetKeywordLocale();
        void SetTermExpansion(int expansion);
        void GetTermExpansion();
        void SetSyntax(int syntax);
        void GetSyntax();
        void SetContentProperties();
        void GetContentProperties();
        void SetColumns([MarshalAs(UnmanagedType.LPWStr)] string value);
        void GetColumns();
        void SetWhere([MarshalAs(UnmanagedType.LPWStr)] string value);
        void GetWhere();
        void SetOrder([MarshalAs(UnmanagedType.LPWStr)] string value);
        void GetOrder();
        void GenerateSql([MarshalAs(UnmanagedType.LPWStr)] string query, out IntPtr sql);
        void WriteProperties();
        void SetMaxResults(int count);
    }
}
