using System.Reflection;
using System.Text.RegularExpressions;

namespace MagicCommunity;

// The project Version generates both this assembly metadata and the packaged
// introduction's offline script. Runtime UI never reads another checkout or a
// mutable installation/ready-state file to decide its own version.
internal static class CommunityVersion
{
    internal const string MetadataKey="MagicCommunity.ProductVersion";
    internal static string Current {get;}=Read(typeof(AppController).Assembly);
    internal static string? Release(string? value)
    {
        if(string.IsNullOrWhiteSpace(value)||value.Length>256)return null;
        string version=value.Split('+',2)[0];
        return Regex.IsMatch(version,@"^(?:0|[1-9]\d*)\.(?:0|[1-9]\d*)\.(?:0|[1-9]\d*)(?:\.(?:0|[1-9]\d*))?(?:-[0-9A-Za-z]+(?:[.-][0-9A-Za-z]+)*)?$",RegexOptions.CultureInvariant)
            ?version:null;
    }
    internal static string Read(Assembly assembly)
    {
        var stamped=assembly.GetCustomAttributes<AssemblyMetadataAttribute>().Where(a=>a.Key==MetadataKey).ToArray();
        if(stamped.Length==1&&Release(stamped[0].Value) is {} current)return current;
        if(Release(assembly.GetCustomAttribute<AssemblyInformationalVersionAttribute>()?.InformationalVersion) is {} informational)return informational;
        if(assembly.GetName().Version is {} numeric&&numeric.Build>=0)
            return numeric.ToString(numeric.Revision>0?4:3);
        throw new InvalidOperationException("当前程序集缺少有效版本信息。");
    }
}
