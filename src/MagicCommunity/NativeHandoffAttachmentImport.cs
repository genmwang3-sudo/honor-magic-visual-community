using System.IO;
using System.Windows.Documents;
using System.Windows.Media.Imaging;
using Node=MagicCommunity.NativeHandoffStorage.Node;

namespace MagicCommunity;

internal sealed partial class NativeHandoffCards
{
    private int attachmentPending;
    private Func<Node[],TextPointer?,bool>? insertEditorFiles;
    private Action<string>? trackEditorAsset;
    internal Task AttachmentOperation{get;private set;}=Task.CompletedTask;

    // UI entry shared by the file picker, editor OLE/paste and desktop OLE.
    // It stores references only. There is no Shell move/copy transaction.
    internal Task AppendFiles(string board,string id,IEnumerable<string> paths,TextPointer? position=null,int maximum=100)
        =>AttachmentOperation=AppendFilesCore(board,id,paths,position,maximum);
    private async Task AppendFilesCore(string board,string id,IEnumerable<string> paths,TextPointer? position,int maximum){
        dispatcher.VerifyAccess();
        if(Interlocked.CompareExchange(ref attachmentPending,1,0)!=0)throw new LayoutEditException("正在插入上一批文件，请稍候。");
        try{
            if(disposed)throw new LayoutEditException("交接服务已关闭。");
            int limit=Math.Clamp(maximum,1,512);string[] files=paths.Take(limit+1).ToArray();if(files.Length==0||files.Length>limit)throw new LayoutEditException($"一次最多插入 {limit} 个文件。");
            var original=Require(board,id).Settings;string stamp=Stamp(original);var active=editing==id?editor:null;
            var entries=await Task.Run(()=>files.Select(FileNode).ToArray());
            if(disposed||active is not null&&!ReferenceEquals(active,editor))throw new LayoutEditException("编辑窗口已关闭，未插入文件。");
            if(editing==id&&editor is not null&&insertEditorFiles is {} insert){if(!insert(entries,position))throw new LayoutEditException("文件已留在编辑草稿中，请核对保存提示。");return;}
            if(Stamp(Require(board,id).Settings)!=stamp)throw new LayoutEditException("准备文件期间卡片已变化，请重新拖入。");
            var next=await Task.Run(()=>{
                var flow=NativeHandoffStorage.Read(original,root,id);if(flow.Skipped>0)throw new LayoutEditException("原交接数据存在无法识别的条目，未覆盖内容。");
                // External text nodes carry only a short head in the payload.
                // Expand them before Write so adding a file never truncates text.
                return NativeHandoffStorage.Write(original,flow.Nodes.Select(n=>n.Type=="text"?n with{Text=NativeHandoffStorage.FullText(n,root,id)}:n).Concat(entries),root,id);
            });
            if(disposed)throw new LayoutEditException("交接服务已关闭。");
            if(editing==id&&editor is not null&&insertEditorFiles is {} opened){if(!opened(entries,null))throw new LayoutEditException("文件已留在编辑草稿中，请核对保存提示。");return;}
            controller.Commit(state=>{var target=DesktopCards.Require(state.Boards.Single(b=>b.Id==board),id);if(target.Type!="system.handoff"||Stamp(target.Settings)!=stamp)throw new LayoutEditException("保存前卡片已变化，请重新拖入。");target.Settings=next;},"已添加交接附件；原文件保持原位置。");
            changed();
        }finally{Volatile.Write(ref attachmentPending,0);}
    }
    internal Task AppendBitmap(string board,string id,BitmapSource source,TextPointer position)=>AttachmentOperation=AppendBitmapCore(board,id,source,position);
    private async Task AppendBitmapCore(string board,string id,BitmapSource source,TextPointer position){
        dispatcher.VerifyAccess();if(Interlocked.CompareExchange(ref attachmentPending,1,0)!=0)throw new LayoutEditException("正在插入上一批附件，请稍候。");string? created=null;bool tracked=false;
        try{
            if(disposed||editing!=id||editor is not{} active||insertEditorFiles is null)throw new LayoutEditException("编辑窗口已关闭。");Require(board,id);
            if((long)source.PixelWidth*source.PixelHeight>16*1024*1024)throw new LayoutEditException("图片像素过大，请先保存成文件再插入。");
            var bitmap=source.IsFrozen?source:source.CloneCurrentValue();if(!bitmap.IsFrozen)bitmap.Freeze();
            var entry=await Task.Run(()=>{var png=new PngBitmapEncoder();png.Frames.Add(BitmapFrame.Create(bitmap));using var stream=new BoundedPngStream();try{png.Save(stream);}catch(Exception error)when(stream.LimitExceeded&&error is not OutOfMemoryException){throw new LayoutEditException("单张截图最多 20 MiB，请另存为文件后插入。");}created=NativeHandoffStorage.SaveImage(root,id,stream.ToArray());return FileNode(created);});
            if(disposed||!ReferenceEquals(editor,active))throw new LayoutEditException("编辑窗口已关闭，未插入图片。");
            trackEditorAsset?.Invoke(entry.Path);tracked=true;if(!insertEditorFiles([entry],position))throw new LayoutEditException("图片已保留在草稿中，请核对保存提示。");
        }finally{try{if(created is not null&&!tracked)Retire(id,[created]);}finally{Volatile.Write(ref attachmentPending,0);}}
    }
    private sealed class BoundedPngStream : MemoryStream{
        internal bool LimitExceeded{get;private set;}
        private void Check(long length){if(length>NativeHandoffStorage.ImageLimit){LimitExceeded=true;throw new LayoutEditException("单张截图最多 20 MiB，请另存为文件后插入。");}}
        public override void Write(byte[] buffer,int offset,int count){Check(Position+count);base.Write(buffer,offset,count);}
        public override void Write(ReadOnlySpan<byte> buffer){Check(Position+buffer.Length);base.Write(buffer);}
        public override void WriteByte(byte value){Check(Position+1);base.WriteByte(value);}
        public override void SetLength(long value){Check(value);base.SetLength(value);}
    }
    private static Node FileNode(string path){
        if(!NativeHandoffStorage.LocalFile(path))throw new LayoutEditException("只能插入本地文件；原文件不会被移动。");
        var file=new FileInfo(path);if(!file.Exists||(file.Attributes&FileAttributes.Directory)!=0)throw new LayoutEditException("文件不存在或是文件夹，未插入附件。");
        string extension=file.Extension.TrimStart('.').ToUpperInvariant();if(extension.Length>8)extension=extension[..8];
        string name=file.Name;if(name.Length>120){string suffix=file.Extension;int keep=Math.Max(1,120-suffix.Length);name=name[..keep]+suffix;if(name.Length>120)name=name[..120];}
        return new("file",Path:file.FullName,Name:name,Extension:extension,Kind:new[]{".png",".jpg",".jpeg",".bmp",".gif",".webp"}.Contains(file.Extension,StringComparer.OrdinalIgnoreCase)?"image":"file",Bytes:file.Length);
    }
}
