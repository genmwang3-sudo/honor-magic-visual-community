using Microsoft.Win32;
using System.Text.RegularExpressions;
namespace MagicCommunity;
internal sealed record ComputerBrandIdentity(string Slug,string Name)
{
    internal string Icon=>Slug.Length==0?"FaComputer":"Brand:"+Slug;
}
internal static class ComputerBrand
{
    private static readonly Lazy<ComputerBrandIdentity> current=new(Read);
    internal static ComputerBrandIdentity Current=>current.Value;
    private static readonly (string Slug,string Name)[] Vendors=[
        ("honor-ring","HONOR 荣耀之环"),
        ("apple","Apple 苹果"),
        ("samsung","Samsung 三星"),
        ("huawei","Huawei 华为"),
        ("honor","HONOR 荣耀"),
        ("xiaomi","Xiaomi 小米"),
        ("oppo","OPPO"),
        ("vivo","vivo"),
        ("oneplus","OnePlus 一加"),
        ("realme","realme 真我"),
        ("meizu","Meizu 魅族"),
        ("zte","ZTE 中兴"),
        ("nokia","Nokia 诺基亚"),
        ("motorola","Motorola 摩托罗拉"),
        ("sony","Sony 索尼"),
        ("google","Google 谷歌"),
        ("microsoft","Microsoft 微软"),
        ("lenovo","Lenovo 联想"),
        ("thinkpad","ThinkPad"),
        ("asus","ASUS 华硕"),
        ("rog","ASUS ROG 玩家国度"),
        ("acer","Acer 宏碁"),
        ("dell","Dell 戴尔"),
        ("alienware","Alienware 外星人"),
        ("hp","HP 惠普"),
        ("msi","MSI 微星"),
        ("razer","Razer 雷蛇"),
        ("toshiba","Toshiba 东芝"),
        ("fujitsu","Fujitsu 富士通"),
        ("lg","LG 乐金"),
        ("sharp","Sharp 夏普"),
        ("blackberry","BlackBerry 黑莓"),
        ("framework","Framework"),
        ("system76","System76"),
        ("tecno","TECNO 传音"),
        ("mechrevo","MECHREVO 机械革命"),
        ("firebat","Firebat 火影"),
        ("firebat-word","FIREBAT 火影字标"),
        ("ipason","iPASON 攀升"),
        ("ipason-word","iPASON 攀升字标"),
        ("predator","Acer Predator 掠夺者")
    ];
    internal static readonly HashSet<string> Bundled=new(Vendors.Select(v=>v.Slug),StringComparer.Ordinal);
    private static ComputerBrandIdentity Read()
    {
        try{using var key=Registry.LocalMachine.OpenSubKey(@"HARDWARE\DESCRIPTION\System\BIOS");return Resolve(key?.GetValue("SystemManufacturer") as string??"",(key?.GetValue("SystemProductName") as string??"")+" "+(key?.GetValue("SystemFamily") as string??""));}
        catch(Exception e)when(e is System.Security.SecurityException or UnauthorizedAccessException or System.IO.IOException){return Resolve("","");}
    }
    internal static ComputerBrandIdentity Resolve(string manufacturer,string model)
    {
        string maker=manufacturer[..Math.Min(512,manufacturer.Length)].Trim().ToUpperInvariant(),product=model[..Math.Min(512,model.Length)].Trim().ToUpperInvariant();
        bool Has(params string[] names)=>names.Any(n=>maker.Contains(n,StringComparison.Ordinal));
        ComputerBrandIdentity Brand(string slug)=>new(slug,Vendors.First(v=>v.Slug==slug).Name);
        if(Has("ASUSTEK","ASUS")&&product.Contains("ROG",StringComparison.Ordinal))return Brand("rog");
        if(Has("LENOVO")&&product.Contains("THINKPAD",StringComparison.Ordinal))return Brand("thinkpad");
        if(Has("ACER")&&product.Contains("PREDATOR",StringComparison.Ordinal))return Brand("predator");
        if(Has("DELL","ALIENWARE")&&product.Contains("ALIENWARE",StringComparison.Ordinal))return Brand("alienware");
        if(Has("HONOR","荣耀"))return Brand("honor-ring");
        if(Has("HUAWEI","华为"))return Brand("huawei");
        if(Has("HEWLETT-PACKARD","HEWLETT PACKARD")||maker=="HP"||maker.StartsWith("HP ",StringComparison.Ordinal))return Brand("hp");
        if(Has("MICRO-STAR","MICRO STAR"))return Brand("msi");
        if(Has("ASUSTEK"))return Brand("asus");
        if(Has("机械革命"))return Brand("mechrevo");
        if(Has("攀升"))return Brand("ipason");
        if(Has("火影"))return Brand("firebat");
        foreach(var vendor in Vendors.Where(v=>v.Slug is not ("honor-ring" or "honor" or "firebat-word" or "ipason-word"))){
            string token=vendor.Slug.ToUpperInvariant();
            bool matches=token.Length<=3?Regex.IsMatch(maker,@"\b"+Regex.Escape(token)+@"\b",RegexOptions.CultureInvariant):maker.Contains(token,StringComparison.Ordinal);
            if(matches)return Brand(vendor.Slug);
        }
        // Generic OEM strings/unknown assembly brands never masquerade as Microsoft.
        return new("","未识别电脑品牌");
    }
}
