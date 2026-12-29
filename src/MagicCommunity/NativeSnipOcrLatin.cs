using System.Text;
using System.Windows;

namespace MagicCommunity;

// Only an explicit OCR request can reach this code. Use the second recognizer as
// local evidence for a short Latin word, never as a replacement for a Chinese line.
internal static class SnipLatinRecovery
{
    private const int MaxRuns=4096, MaxChanges=64;
    private static bool Han(char c)=>c is >= '\u3400' and <= '\u9fff' or >= '\uf900' and <= '\ufaff';
    private static bool SameLine(Rect a,Rect b)=>
        Math.Min(a.Bottom,b.Bottom)-Math.Max(a.Top,b.Top)>=.55*Math.Min(a.Height,b.Height);
    private static bool Between(SnipPage page,SnipRun a,SnipRun b)
    {
        double gap=b.Box.Left-a.Box.Right,h=Math.Max(a.Box.Height,b.Box.Height);
        return gap>=1.25*h&&gap<=10*h&&SameLine(a.Box,b.Box)&&
            Han(page.Text[a.End-1])&&Han(page.Text[b.Start])&&
            page.Text.AsSpan(a.End,b.Start-a.End).Trim().IsEmpty;
    }

    internal static Int32Rect Region(SnipPage page,int width,int height)
    {
        if(page.Runs.Count is <2 or >MaxRuns||!page.Text.Any(Han))return default;
        Rect bounds=Rect.Empty;
        SnipRun? last=null;
        foreach(var run in page.Runs)
        {
            Rect box=run.Box;
            if(last!=null&&Between(page,last,run))bounds.Union(Rect.Union(last.Box,box));
            if(char.IsAsciiLetter(page.Text[run.Start])&&
               (run.End-run.Start==1||
                last!=null&&char.IsAsciiLetter(page.Text[last.End-1])&&
                box.Left-last.Box.Right<=.22*box.Height&&SameLine(last.Box,box)))
                bounds.Union(box);
            last=run;
        }
        if(bounds.IsEmpty)return default;
        // Context on both sides helps recover a broken word, while the pixel
        // budget bounds the extra work even when the selection spans screens.
        bounds.Inflate(160,28);
        bounds.Intersect(new Rect(0,0,width,height));
        if(bounds.IsEmpty)return default;
        int x=(int)Math.Floor(bounds.X),y=(int)Math.Floor(bounds.Y);
        int w=(int)Math.Ceiling(bounds.Right)-x,h=(int)Math.Ceiling(bounds.Bottom)-y;
        return w<16||h<16||(long)w*h>2_000_000?default:new(x,y,w,h);
    }

    private sealed record Change(int First,int Limit,string Word,Rect Box);
    internal static SnipPage Merge(SnipPage source,SnipPage english,Int32Rect crop,double scale)
    {
        var runs=source.Runs;
        if(runs.Count is <2 or >MaxRuns||english.Runs.Count is 0 or >512||scale is not (1 or 2))return source;
        var edits=new List<Change>();
        foreach(var token in english.Runs)
        {
            if(edits.Count>=MaxChanges)break;
            var word=english.Text.AsSpan(token.Start,token.End-token.Start);
            if(word.Length is <3 or >32)continue;
            bool plain=true;
            foreach(char c in word)if(!char.IsAsciiLetter(c)){plain=false;break;}
            if(!plain)continue;
            Rect box=new(crop.X+token.Box.X/scale,crop.Y+token.Box.Y/scale,token.Box.Width/scale,token.Box.Height/scale);
            if(box.Width<1.05*box.Height||box.Height<5)continue;
            int first=-1,end=-1,space=-1;
            for(int i=0;i<runs.Count;i++){
                var r=runs[i];
                if(!SameLine(r.Box,box))continue;
                if(i>0&&runs[i-1].Box.Right<=box.Left+1&&r.Box.Left>=box.Right-1&&Between(source,runs[i-1],r)&&
                    box.Height>=.45*r.Box.Height&&box.Height<=1.35*r.Box.Height&&
                    box.Width>=.55*(r.Box.Left-runs[i-1].Box.Right))space=i;
                if(Math.Min(r.Box.Right,box.Right)-Math.Max(r.Box.Left,box.Left)<.6*r.Box.Width)continue;
                if(first<0)first=i;
                end=i+1;
            }
            if(first<0){
                if(space>=0)edits.Add(new(space,space,word.ToString(),box));
                continue;
            }
            if(!Supported(source,word,box,first,end))continue;
            edits.Add(new(first,end,word.ToString(),box));
        }
        if(edits.Count==0)return source;
        var result=new StringBuilder(source.Text.Length);
        var mapped=new List<SnipRun>(runs.Count);
        int pos=0,k=0,priorInsert=-1;
        void Consume(int limit){
            while(k<limit){
                var r=runs[k++];
                int offset=result.Length-pos;
                result.Append(source.Text,pos,r.End-pos);
                mapped.Add(new(r.Start+offset,r.End+offset,r.Box));
                pos=r.End;
            }
        }
        foreach(var change in edits.OrderBy(a=>a.First)){
            if(change.First<k)continue;
            Consume(change.First);
            var first=runs[k];
            bool insert=change.First==change.Limit;
            if(insert){
                if(k==priorInsert)continue;
                priorInsert=k;
                result.Append(' ');
            }else result.Append(source.Text,pos,first.Start-pos);
            int start=result.Length;
            result.Append(change.Word);
            mapped.Add(new(start,result.Length,change.Box));
            if(insert){result.Append(' ');pos=first.Start;}
            else {
                pos=runs[change.Limit-1].End;k=change.Limit;
                if(pos<source.Text.Length&&Han(source.Text[pos]))result.Append(' ');
            }
        }
        Consume(runs.Count);
        result.Append(source.Text,pos,source.Text.Length-pos);
        return result.Length>65536?source:new(result.ToString(),mapped);
    }

    private static bool Supported(SnipPage page,ReadOnlySpan<char> word,Rect box,int first,int limit)
    {
        var a=page.Runs[first];var b=page.Runs[limit-1];
        var span=page.Text.AsSpan(a.Start,b.End-a.Start);
        if(span.SequenceEqual(word)||span.Length>48||span.ContainsAny('\n','\r'))return false;
        if(Math.Abs(a.Box.Left-box.Left)>Math.Max(2,box.Height*.35)||
            Math.Abs(b.Box.Right-box.Right)>Math.Max(2,box.Height*.35))return false;
        for(int i=first;i<limit;i++)if(!SameLine(page.Runs[i].Box,box))return false;
        Span<char> latin=stackalloc char[48];
        int n=0,han=0,punctuation=0;
        foreach(char c in span){
            if(char.IsAsciiLetter(c))latin[n++]=c;
            else if(Han(c))han++;
            else if("。，·．".Contains(c))punctuation++;
            else if(!char.IsWhiteSpace(c))return false;
        }
        // An intact word wins. Never overwrite an unrelated label or numbers.
        if(han+punctuation==0)
            return span.Length>n&&word.Equals(latin[..n],StringComparison.OrdinalIgnoreCase);
        return n>0&&han<=1&&punctuation==1&&word.StartsWith(latin[..n],StringComparison.OrdinalIgnoreCase)&&
            char.IsAsciiLetter(span[0])&&n<word.Length;
    }
}
