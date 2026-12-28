using System.IO;
using System.Text.Json;
namespace MagicCommunity;

// Logical layout remains unchanged. Only bar content uses the selected physical scale.
internal sealed record BarSizingPreferences(int ToolbarPixels,int DockPixels,int DockHoverPercent=0,bool DockHoverYields=false,int DockHoverLiftPixels=BarSizingPreferences.DefaultDockLiftPixels,bool DockShowAllIcons=false,int SecondaryToolbarPixels=0,int SecondaryDockPixels=0)
{
    internal const int ToolbarMin=24,ToolbarMax=96,DockMin=32,DockMax=160;
    internal const int DockHoverMin=100,DockHoverMax=200;
    internal const int DefaultDockLiftPixels=10,MaxDockLiftPixels=24;
    internal static BarSizingPreferences Configured(CommunityPreferences p)=>new(p.ToolbarPixelHeight,p.DockPixelHeight,
        p.DockHoverPercent,p.DockHoverYields,p.DockHoverLiftPixels,p.DockShowAllIcons,p.SecondaryToolbarPixelHeight,p.SecondaryDockPixelHeight);
    internal static BarSizingPreferences From(CommunityPreferences p,BarSizingPreferences? initial=null)
    {
        int toolbar=p.ToolbarPixelHeight==0?initial?.ToolbarPixels??40:p.ToolbarPixelHeight;
        int dock=p.DockPixelHeight==0?initial?.DockPixels??64:p.DockPixelHeight;
        // Older installations used a single saved size on all displays.
        return Configured(p) with {
            ToolbarPixels=toolbar,DockPixels=dock,
            SecondaryToolbarPixels=p.SecondaryToolbarPixelHeight==0?toolbar:p.SecondaryToolbarPixelHeight,
            SecondaryDockPixels=p.SecondaryDockPixelHeight==0?dock:p.SecondaryDockPixelHeight
        };
    }
    internal BarSizingPreferences ForDisplay(bool primary)=>primary?this:this with{
        ToolbarPixels=SecondaryToolbarPixels==0?ToolbarPixels:SecondaryToolbarPixels,
        DockPixels=SecondaryDockPixels==0?DockPixels:SecondaryDockPixels
    };
    internal void Apply(CommunityPreferences p){
        p.ToolbarPixelHeight=ToolbarPixels;
        p.DockPixelHeight=DockPixels;
        p.SecondaryToolbarPixelHeight=SecondaryToolbarPixels;
        p.SecondaryDockPixelHeight=SecondaryDockPixels;
        p.DockHoverPercent=DockHoverPercent;
        p.DockHoverYields=DockHoverYields;
        p.DockHoverLiftPixels=DockHoverLiftPixels;
        p.DockShowAllIcons=DockShowAllIcons;
    }
    internal static void Normalize(CommunityPreferences p){
        if(p.ToolbarPixelHeight!=0)p.ToolbarPixelHeight=Math.Clamp(p.ToolbarPixelHeight,ToolbarMin,ToolbarMax);
        if(p.DockPixelHeight!=0)p.DockPixelHeight=Math.Clamp(p.DockPixelHeight,DockMin,DockMax);
        if(p.SecondaryToolbarPixelHeight!=0)p.SecondaryToolbarPixelHeight=Math.Clamp(p.SecondaryToolbarPixelHeight,ToolbarMin,ToolbarMax);
        if(p.SecondaryDockPixelHeight!=0)p.SecondaryDockPixelHeight=Math.Clamp(p.SecondaryDockPixelHeight,DockMin,DockMax);
        if(p.DockHoverPercent!=0)p.DockHoverPercent=Math.Clamp(p.DockHoverPercent,DockHoverMin,DockHoverMax);
        p.DockHoverLiftPixels=Math.Clamp(p.DockHoverLiftPixels,0,MaxDockLiftPixels);
    }
    internal static BarSizingPreferences Initialize(AppController controller,JsonElement toolbar,JsonElement dock,double primaryScale){
        var preferences=CommunityPreferences.TryLoad(controller.Root);
        // The previous renderer truncated (icon + padding on both sides) * DPI.
        // Save that target once so later display or DPI changes do not change it.
        var legacy=new BarSizingPreferences(
            (int)Math.Clamp(Basis(toolbar,false)*primaryScale,ToolbarMin,ToolbarMax),
            (int)Math.Clamp(Basis(dock,true)*primaryScale,DockMin,DockMax));
        var initial=From(preferences??new(),legacy);
        if(preferences is not null&&!controller.Store.ReadOnly&&Configured(preferences)!=initial){
            initial.Apply(preferences);
            try{StateStore.AtomicWrite(Path.Combine(controller.Root,CommunityPreferences.RelativePath),JsonSerializer.Serialize(preferences),null);}
            catch(Exception e)when(e is IOException or UnauthorizedAccessException){controller.Log("bar_sizing_migration_unsaved",new{type=e.GetType().Name});}
        }
        return initial;
    }
    internal static BarSizingPreferences Read(JsonElement request,BarSizingPreferences fallback,bool primary){
        if(!request.TryGetProperty("barSizing",out var value))return fallback;
        if(value.ValueKind!=JsonValueKind.Object)throw new InvalidDataException("栏尺寸设置无效。");
        int Pixels(string name,int min,int max){if(!value.TryGetProperty(name,out var v)||v.ValueKind!=JsonValueKind.Number||!v.TryGetInt32(out int n)||n<min||n>max)throw new InvalidDataException("栏尺寸超出支持范围。");return n;}
        int hoverPercent=fallback.DockHoverPercent;
        if(value.TryGetProperty("dockHoverPercent",out var hover)&&
            (hover.ValueKind!=JsonValueKind.Number||!hover.TryGetInt32(out hoverPercent)||
            (hoverPercent!=0&&(hoverPercent<DockHoverMin||hoverPercent>DockHoverMax))))throw new InvalidDataException("Dock 悬停大小超出支持范围。");
        bool hoverYields=fallback.DockHoverYields;
        if(value.TryGetProperty("dockHoverYields",out var yields)){
            if(yields.ValueKind is not (JsonValueKind.True or JsonValueKind.False))throw new InvalidDataException("Dock 悬停模式无效。");
            hoverYields=yields.GetBoolean();
        }
        int hoverLift=value.TryGetProperty("dockHoverLiftPixels",out _)
            ? Pixels("dockHoverLiftPixels",0,MaxDockLiftPixels)
            : fallback.DockHoverLiftPixels;
        bool showAll=fallback.DockShowAllIcons;
        if(value.TryGetProperty("dockShowAllIcons",out var fit)){
            if(fit.ValueKind is not (JsonValueKind.True or JsonValueKind.False))throw new InvalidDataException("Dock 显示全部图标设置无效。");
            showAll=fit.GetBoolean();
        }
        int toolbar=Pixels("toolbarPixels",ToolbarMin,ToolbarMax),dock=Pixels("dockPixels",DockMin,DockMax);
        var updated=fallback with{DockHoverPercent=hoverPercent,DockHoverYields=hoverYields,
            DockHoverLiftPixels=hoverLift,DockShowAllIcons=showAll};
        return primary?updated with{ToolbarPixels=toolbar,DockPixels=dock}
            :updated with{SecondaryToolbarPixels=toolbar,SecondaryDockPixels=dock};
    }
    internal void Commit(AppController controller,BarSizingPreferences expected,Action saveLayout,BarSizingPreferences? initial=null){
        if(controller.Store.ReadOnly)throw new InvalidOperationException("当前配置为只读。");
        var latest=CommunityPreferences.Load(controller.Root);
        if(From(latest,initial)!=expected)throw new LayoutEditException("栏尺寸已在其它窗口修改，请取消后重新打开设置。");
        if(this==expected){saveLayout();return;}
        var stored=Configured(latest);
        string file=Path.Combine(controller.Root,CommunityPreferences.RelativePath);
        Apply(latest);StateStore.AtomicWrite(file,JsonSerializer.Serialize(latest),null);
        try{saveLayout();}
        catch(Exception original){
            // No UI notification is emitted until the layout commit succeeds.
            // Restore the previous stored values and retain unrelated preferences.
            try{var rollback=CommunityPreferences.Load(controller.Root);if(Configured(rollback)==this){stored.Apply(rollback);StateStore.AtomicWrite(file,JsonSerializer.Serialize(rollback),null);}}
            catch(Exception failure){throw new IOException("布局未保存，栏尺寸恢复失败，请重新打开设置检查。",new AggregateException(original,failure));}
            throw;
        }
    }
    private static double Number(JsonElement value,string key,double fallback)=>
        value.ValueKind==JsonValueKind.Object&&value.TryGetProperty(key,out var property)&&
        property.ValueKind==JsonValueKind.Number&&property.TryGetDouble(out double number)&&double.IsFinite(number)?number:fallback;
    private static double Basis(JsonElement settings,bool dock)=>
        Math.Max(1,Number(settings,dock?"size":"itemSize",dock?40:16)+2*Number(settings,"padding",8));

    internal readonly record struct Metrics(double Scale,int BodyPixels,int MarginPixels){internal int Reservation=>BodyPixels+2*MarginPixels;}
    internal Metrics Resolve(bool dock,JsonElement settings,double crossPixels){
        double basis=Basis(settings,dock);
        double margin=Math.Max(0,Number(settings,"margin",dock?8:0));
        double scale=(dock?DockPixels:ToolbarPixels)/basis;
        // A tiny display clamps only the effective size; the saved target survives.
        scale=Math.Max(.01,Math.Min(scale,Math.Max(1,crossPixels-32)/(basis+2*margin)));
        static int Round(double value)=>(int)Math.Floor(value+.5);
        return new(scale,Math.Max(1,Round(basis*scale)),Round(margin*scale));
    }
}
