namespace MagicCommunity;

// Cover density is separate from the occupied desktop cells. Legacy folders
// omit this field and retain their existing cover and footprint.
public static class DesktopFolderLayouts
{
    public const string Grid = "grid", Grid3x3 = "grid-3x3", Row3 = "row-3", AppDrawer = "app-drawer", Hero = "hero";

    public static bool Valid(int columns,int rows,string? coverLayout) => coverLayout switch
    {
        null or Grid or Grid3x3 or Hero => true,
        AppDrawer => columns >= 2 && columns % 2 == 0,
        Row3 => (columns,rows)==(2,1),
        _ => false
    };

    public static string? ForResize(int columns,int rows,string? coverLayout)
    {
        if(!Valid(columns,rows,coverLayout))throw new LayoutEditException("文件夹图标布局与占用网格不匹配。");
        if(coverLayout is not null)return coverLayout;
        return (columns,rows) switch
        {
            (2,1) => Row3,
            // The previous layout used an untyped 2×4 value for the transposed 4×2 cover.
            (2,4) => Grid,
            _ => null
        };
    }
}
