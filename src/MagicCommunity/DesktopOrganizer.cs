using System.IO;
using System.Text.RegularExpressions;

namespace MagicCommunity;

internal sealed record OrganizeResult(Board Board,int MovedCount,int CreatedFolders,int ReusedFolders);

// Layout-only tidy-up of one screen. Loose root references move into big
// folders on a copy of the board; nothing on disk is read, moved or renamed,
// so Ctrl+Z restores the previous layout exactly.
internal static class DesktopOrganizer
{
    internal const string Apps="应用";
    private const int MaxBoxes=100,MaxTopicLength=24;
    private const RegexOptions Options=RegexOptions.Compiled|RegexOptions.IgnoreCase|RegexOptions.CultureInvariant;
    private static readonly string[] Types=["文件夹","文档","表格与演示","图片","音视频","压缩包","代码与配置","安装包","其他文件"];
    private static readonly string[] Applications=[".exe",".lnk",".url",".appref-ms",".msc"];
    private static readonly Dictionary<string,string> Extensions=Buckets(
        "文档",".doc .docx .pdf .txt .md .rtf .wps .odt .pages .epub",
        "表格与演示",".xls .xlsx .csv .et .ppt .pptx .dps .key",
        "图片",".png .jpg .jpeg .webp .gif .bmp .svg .ico .heic .tif .tiff .psd .ai",
        "音视频",".mp4 .mkv .avi .mov .wmv .flv .webm .mp3 .wav .flac .aac .ogg .m4a",
        "压缩包",".zip .rar .7z .tar .gz .bz2 .xz .iso",
        "代码与配置",".cs .cpp .c .h .hpp .py .js .ts .tsx .jsx .json .xml .yaml .yml .html .css .sql .sh .ps1 .bat .cmd .java .go .rs",
        "安装包",".msi .msix .appx .cab");
    private static Dictionary<string,string> Buckets(params string[] pairs)
    {
        var map=new Dictionary<string,string>(StringComparer.OrdinalIgnoreCase);
        for(int i=0;i<pairs.Length;i+=2)foreach(string extension in pairs[i+1].Split(' '))map[extension]=pairs[i];
        return map;
    }
    // Generic stems never name a related group. Bucket names are reserved too,
    // so a "应用_说明.pdf" pair cannot land among the shortcuts.
    private static readonly string[] Stops=[..Types.Where(type=>type is not ("文档" or "图片")),Apps,"新建","未命名","屏幕截图","截图","微信图片","微信文件","文本文档","照片","视频","音频","桌面","img","dsc","screenshot","image","photo","video","audio","new","copy","temp","tmp","test","untitled","document","file","download","wechat","qq"];
    private static readonly Regex[] Suffixes=[
        new(@"\s*[\(（]\d+[\)）]$",Options),
        new(@"[\s_\-\.·]*(副本|copy|final|draft|修改版|定稿|最终版)$",Options),
        new(@"[\s_\-\.]*v\d+(\.\d+)*$",Options),
        new(@"[\s_\-\.]*\d+$",Options)];
    private static readonly char[] Splitters=[' ','\t','\u3000','_','-','·','—','、'];
    private static readonly char[] Trimmable=[..Enumerable.Range(0,10).Select(digit=>(char)('0'+digit)),'.',..Splitters];

    internal static bool IsApplication(DesktopItem item)=>!item.IsFolder&&Applications.Contains(Extension(item),StringComparer.OrdinalIgnoreCase);
    internal static string TypeOf(DesktopItem item)=>item.IsFolder?"文件夹":Extensions.GetValueOrDefault(Extension(item))??"其他文件";
    private static string Extension(DesktopItem item)
    {
        string extension=Path.GetExtension(item.Target);
        return extension.Length>0?extension:Path.GetExtension(item.Name);
    }

    internal static string Stem(DesktopItem item)
    {
        string stem=(item.IsFolder?item.Name:Path.GetFileNameWithoutExtension(item.Name)).Trim();
        for(bool again=true;again;){
            again=false;
            foreach(var suffix in Suffixes){
                string next=suffix.Replace(stem,"");
                if(next.Length<stem.Length){stem=next.Trim();again=stem.Length>0;}
                if(stem.Length==0)return "";
            }
        }
        return stem;
    }

    // The first segment names the subject; leading numbers only order files.
    internal static string? ExtractTopic(DesktopItem item)
    {
        var parts=Stem(item).Split(Splitters,StringSplitOptions.RemoveEmptyEntries).Select(part=>part.Trim()).Where(part=>part.Length>0).ToArray();
        string? first=parts.FirstOrDefault(part=>!part.All(char.IsDigit));
        return parts.Length>1&&first is not null&&Usable(first)?first:null;
    }

    // Files without a usable first segment are compared with every other
    // remaining file; the longest shared prefix becomes their topic.
    private static string? SharedTopic(string stem,string[] stems,int index)
    {
        string? best=null;
        for(int i=0;i<stems.Length;i++){
            if(i==index)continue;
            string prefix=CommonPrefix(stem,stems[i]).TrimEnd(Trimmable);
            if(prefix.Length>0&&LongEnough(prefix)&&!Generic(prefix)&&(best is null||prefix.Length>best.Length))best=prefix;
        }
        return best;
    }
    private static string CommonPrefix(string a,string b)
    {
        int n=Math.Min(a.Length,b.Length),i=0;
        while(i<n&&char.ToLowerInvariant(a[i])==char.ToLowerInvariant(b[i]))i++;
        return a[..i];
    }
    private static bool Cjk(char c)=>c is >= '\u3400' and <= '\u9fff' or >= '\uf900' and <= '\ufaff';
    private static bool LongEnough(string topic)=>topic.Count(Cjk)>=2||topic.Count(char.IsAsciiLetter)>=4;
    private static bool Valid(string topic)
    {
        int letters=topic.Count(char.IsLetter);
        return topic.Any(Cjk)?letters>=2:topic.Trim().Length>=3&&letters>=2;
    }
    private static bool Stop(string topic)=>Stops.Contains(topic.Trim(),StringComparer.OrdinalIgnoreCase);
    private static bool Usable(string topic)=>Valid(topic)&&!Stop(topic);
    // Truncate between characters, never inside a surrogate pair.
    internal static string FolderName(string topic)=>topic.Length<=MaxTopicLength?topic:topic[..(char.IsLowSurrogate(topic[MaxTopicLength])?MaxTopicLength-1:MaxTopicLength)];
    // A prefix that merely starts with a generic word is still an auto-name
    // ("新建文件夹", "DSCN", "QQ截图") unless a real word follows it
    // ("视频剪辑教程", "temperature").
    private static bool Generic(string topic)
    {
        string value=topic.Trim();
        if(Stop(value))return true;
        foreach(string stop in Stops){
            if(value.Length<=stop.Length||!value.StartsWith(stop,StringComparison.OrdinalIgnoreCase))continue;
            string rest=value[stop.Length..].TrimStart(Splitters).TrimStart('.',' ');
            if(rest.Length==0||Generic(rest)||rest.Count(char.IsLetter)<=3&&rest.Count(char.IsAsciiLetter)<3)return true;
        }
        return false;
    }

    internal static OrganizeResult Organize(Board original,AccessoryProjection projection)
    {
        var board=DesktopGridLayout.Copy(original);
        var candidates=board.RootItems.Where(item=>!item.IsVirtual).ToArray();
        if(candidates.Length==0)return new(board,0,0,0);
        var applications=candidates.Where(IsApplication).ToHashSet();
        var rest=candidates.Where(item=>!applications.Contains(item)).ToArray();
        var stems=rest.Select(Stem).ToArray();
        var topics=rest.Select((item,i)=>ExtractTopic(item)??SharedTopic(stems[i],stems,i)).ToArray();
        var related=new Dictionary<string,List<DesktopItem>>(StringComparer.OrdinalIgnoreCase);
        for(int i=0;i<rest.Length;i++)if(topics[i] is {} topic){
            string key=topic.Trim();
            if(!related.TryGetValue(key,out var members))related[key]=members=[];
            members.Add(rest[i]);
        }
        var groups=new List<(string Name,List<DesktopItem> Items)>();
        if(applications.Count>0)groups.Add((Apps,[..applications]));
        groups.AddRange(related.Where(pair=>pair.Value.Count>=2).OrderBy(pair=>pair.Key,StringComparer.OrdinalIgnoreCase).ThenBy(pair=>pair.Key,StringComparer.Ordinal)
            .Select(pair=>(FolderName(pair.Key),pair.Value)));
        // The store rejects a screen with more than 100 boxes: surplus related
        // groups fall back to their type buckets; only then do items stay put.
        bool Existing((string Name,List<DesktopItem> Items) group)=>board.Boxes.Any(box=>string.Equals(box.Name,group.Name,StringComparison.OrdinalIgnoreCase));
        int room=MaxBoxes-board.Boxes.Count;
        while(groups.Count>0&&groups.Count(group=>!Existing(group))>room)groups.RemoveAt(groups.Count-1);
        var loose=rest.Where(item=>!groups.Any(group=>group.Items.Contains(item))).ToArray();
        var buckets=Types.Where(type=>loose.Any(item=>TypeOf(item)==type)).Select(type=>(Name:type,Items:loose.Where(item=>TypeOf(item)==type).ToList())).ToList();
        while(buckets.Count>0&&groups.Concat(buckets).Count(group=>!Existing(group))>room)buckets.RemoveAt(buckets.Count-1);
        var moved=new HashSet<DesktopItem>(groups.Concat(buckets).SelectMany(group=>group.Items));
        if(moved.Count==0)return new(board,0,0,0);
        // Vacate the collected cells first so a new folder can reuse them.
        board.RootItems.RemoveAll(moved.Contains);
        foreach(var item in moved)DesktopPages.Forget(board,DesktopGridActions.ItemKey(item));
        int created=0,reused=0;
        foreach(var (name,items) in groups.Concat(buckets)){
            var box=board.Boxes.FirstOrDefault(box=>string.Equals(box.Name,name,StringComparison.OrdinalIgnoreCase));
            if(box is null){
                int w=2,h=2;GridRect? slot=null;
                if(board.Grid is not null){
                    foreach(var size in InitialSizes(items.Count)){
                        if(Reserve(board,size.W,size.H) is {} candidate){w=size.W;h=size.H;slot=candidate;break;}
                    }
                }else{
                    var preferred=InitialSizes(items.Count)[0];w=preferred.W;h=preferred.H;
                }
                box=new Box{Name=name,Columns=w,Rows=h};board.Boxes.Add(box);
                // A full page has no slot here; Ensure then uses another page, adds
                // one, or keeps the folder recoverable as unplaced.
                if(slot is not null)board.Grid!.Placements.Add(DesktopGridActions.FolderKey(box),slot);
                created++;
            }else reused++;
            foreach(var item in items)if(!box.Items.Any(row=>string.Equals(row.Target,item.Target,StringComparison.OrdinalIgnoreCase)))box.Items.Add(item);
        }
        UnifiedDesktopGrid.Ensure(board,projection);
        DesktopGridActions.Validate(board);
        DesktopSort.Manual(board);
        return new(board,moved.Count,created,reused);
    }
    private static (int W,int H)[] InitialSizes(int count)=>count>=9?[(4,4),(4,2),(2,2)]:count>=5?[(4,2),(2,2)]:[(2,2)];
    private static GridRect? Reserve(Board board,int w,int h)
    {
        try{return DesktopGridActions.ReserveSpace(board,w,h);}
        catch(LayoutEditException){return null;}
    }
}
