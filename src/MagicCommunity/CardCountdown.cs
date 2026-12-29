using System.Globalization;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Automation;

namespace MagicCommunity;

internal static class CardCountdown
{
    internal static JsonElement Validate(JsonElement value,bool allowEmpty)
    {
        DesktopCards.ValidateSettings(value);
        int count=value.EnumerateObject().Count();
        string? asset=Background(value);
        string preset=Appearance(value);
        if(value.TryGetProperty("background",out _)&&asset is null||
           value.TryGetProperty("coverAppearance",out var mode)&&(asset is null||
           mode.ValueKind!=JsonValueKind.String||mode.GetString()!=preset))
            throw new LayoutEditException("倒数日背景无效。");
        count-=(asset is null?0:1)+(value.TryGetProperty("coverAppearance",out _)?1:0);
        if(count==0&&asset is not null)return WithBackground(JsonSerializer.SerializeToElement(new{}),asset,preset);
        if(allowEmpty&&count==0)return value.Clone();
        if(count!=2||!value.TryGetProperty("label",out var name)||name.ValueKind!=JsonValueKind.String||
           !value.TryGetProperty("target",out var day)||day.ValueKind!=JsonValueKind.String)
            throw new LayoutEditException("请填写事项和目标日期。");
        string original=name.GetString()!,label=original.Trim();
        if(label.Length is <1 or >12||original.Any(char.IsControl))
            throw new LayoutEditException("请填写 1 至 12 个字符的事项名称。");
        if(!DateOnly.TryParseExact(day.GetString(),"yyyy-MM-dd",CultureInfo.InvariantCulture,DateTimeStyles.None,out var date)||
           date.Year is <1900 or >2199)throw new LayoutEditException("请选择 1900 至 2199 年之间的有效日期。");
        return WithBackground(JsonSerializer.SerializeToElement(new{label,target=day.GetString()}),asset,preset);
    }

    internal static string? Background(JsonElement settings)=>
        settings.TryGetProperty("background",out var value)&&value.ValueKind==JsonValueKind.String&&
        value.GetString() is {Length:64} key&&key.All(c=>char.IsAsciiHexDigitUpper(c))?key:null;

    internal static string Appearance(JsonElement settings)=>
        settings.TryGetProperty("coverAppearance",out var mode)&&mode.ValueKind==JsonValueKind.String&&
        mode.GetString() is "ultra" or "mist"?mode.GetString()!:"clear";

    internal static JsonElement WithBackground(JsonElement settings,string? asset,string preset)
    {
        var next=System.Text.Json.Nodes.JsonNode.Parse(settings.GetRawText())!.AsObject();
        if(asset is null){next.Remove("background");next.Remove("coverAppearance");}
        else{next["background"]=asset;next["coverAppearance"]=preset;}
        return JsonSerializer.SerializeToElement(next);
    }

    internal static JsonElement? Edit(JsonElement current)
    {
        var window=new CommunityWindow{Title="编辑倒数日",Width=380,MinWidth=310,SizeToContent=SizeToContent.Height,
            ShowInTaskbar=false,WindowStartupLocation=WindowStartupLocation.CenterScreen,FontFamily=CommunityFont.Family};
        var theme=new NativeWpfTheme();theme.Apply(window);window.Background=theme.Background;window.Foreground=theme.Ink;
        var panel=new StackPanel{Margin=new(22)};
        var label=new TextBox{MaxLength=12,Padding=new(6),Margin=new(0,5,0,14)};
        var picker=new DatePicker{DisplayDateStart=new DateTime(1900,1,1),DisplayDateEnd=new DateTime(2199,12,31),
            Margin=new(0,5,0,8),SelectedDateFormat=DatePickerFormat.Short};
        AutomationProperties.SetName(label,"事项名称");AutomationProperties.SetName(picker,"目标日期");
        if(current.TryGetProperty("label",out var old)&&old.ValueKind==JsonValueKind.String)label.Text=old.GetString()!;
        if(current.TryGetProperty("target",out var target)&&target.ValueKind==JsonValueKind.String&&
            DateTime.TryParseExact(target.GetString(),"yyyy-MM-dd",CultureInfo.InvariantCulture,DateTimeStyles.None,out var day)
            &&day.Year is >=1900 and <=2199)picker.SelectedDate=day;
        var error=new TextBlock{TextWrapping=TextWrapping.Wrap,Foreground=theme.Muted};
        var actions=new StackPanel{Orientation=Orientation.Horizontal,HorizontalAlignment=HorizontalAlignment.Right,Margin=new(0,14,0,0)};
        var cancel=new Button{Content="取消",IsCancel=true,MinWidth=76};
        var save=new Button{Content="保存",IsDefault=true,MinWidth=76,Margin=new(10,0,0,0)};
        actions.Children.Add(cancel);actions.Children.Add(save);
        panel.Children.Add(new TextBlock{Text="事项名称（最多 12 个字符）"});panel.Children.Add(label);
        panel.Children.Add(new TextBlock{Text="目标日期"});panel.Children.Add(picker);
        panel.Children.Add(error);panel.Children.Add(actions);window.Content=panel;
        JsonElement? result=null;
        save.Click+=(_,_)=>{
            try{
                if(picker.SelectedDate is not DateTime selected)throw new LayoutEditException("请选择目标日期。");
                result=Validate(WithBackground(JsonSerializer.SerializeToElement(new{label=label.Text,
                    target=selected.ToString("yyyy-MM-dd",CultureInfo.InvariantCulture)}),Background(current),Appearance(current)),false);
                window.DialogResult=true;
            }catch(LayoutEditException e){error.Text=e.Message;}
        };
        window.Loaded+=(_,_)=>label.Focus();
        return window.ShowDialog()==true?result:null;
    }
}
