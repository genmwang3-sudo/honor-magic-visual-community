using System.Globalization;
using System.Text;
using System.Windows;
using System.Windows.Media;

namespace MagicCommunity;

// Word rectangles use physical pixels relative to the exported bitmap, including its shadow.
internal sealed record SnipWord(string Text,Rect Box);
internal sealed record SnipRun(int Start,int End,Rect Box);
internal sealed record SnipPage(string Text,IReadOnlyList<SnipRun> Runs)
{
    internal sealed class Builder
    {
        private readonly StringBuilder text=new();
        private readonly List<SnipRun> runs=[];
        private static bool Han(int c)=>c is >=0x3400 and <=0x4dbf or >=0x4e00 and <=0x9fff or
            >=0xf900 and <=0xfaff or >=0x20000 and <=0x323af;
        private static bool ChinesePunctuation(int c)=>c is '，' or '。' or '！' or '？' or '、' or '：' or '；' or '“' or '”' or '（' or '）' or '《' or '》';
        internal static string Normalize(string value)
        {
            var result=new StringBuilder(value.Length);
            bool afterHan=false,afterPunctuation=false;
            int gap=-1,offset=0;
            foreach(var rune in value.EnumerateRunes())
            {
                if((afterHan||afterPunctuation)&&rune.Value is 32 or 0x3000 or 0xa0 or 0x2009){if(gap<0)gap=offset;offset++;continue;}
                bool han=Han(rune.Value),punctuation=ChinesePunctuation(rune.Value);
                if(gap>=0&&!han&&!(afterHan&&punctuation))result.Append(value,gap,offset-gap);
                gap=-1;offset+=rune.Utf16SequenceLength;
                result.Append(rune);afterHan=han;afterPunctuation=punctuation;
            }
            if(gap>=0)result.Append(value,gap,offset-gap);
            return result.ToString();
        }
        internal void Add(string line,IReadOnlyList<SnipWord> words)
        {
            if(text.Length+line.Length+2>65536||runs.Count+words.Count>16384)
                throw new NativeSnipOcr.Problem("文字过多，请缩小选区后重试。");
            if(text.Length!=0)text.AppendLine();
            int start=text.Length,first=runs.Count;
            string normalized=Normalize(line.Trim());
            text.Append(normalized);
            int next=0;
            foreach(var word in words)
            {
                string part=Normalize(word.Text.Trim());
                if(part.Length==0||word.Box.IsEmpty||word.Box.Width<=0||word.Box.Height<=0)continue;
                int at=normalized.IndexOf(part,next,StringComparison.Ordinal);
                if(at<0)continue; // Never invent a hit area for a token we cannot identify.
                next=at+part.Length;
                var chars=StringInfo.ParseCombiningCharacters(part);
                if(chars.Length>1&&part.EnumerateRunes().All(r=>Han(r.Value)||ChinesePunctuation(r.Value))){
                    if(runs.Count+chars.Length>16384)throw new NativeSnipOcr.Problem("文字过多，请缩小选区后重试。");
                    double step=word.Box.Width/chars.Length;
                    for(int i=0;i<chars.Length;i++)
                        runs.Add(new(start+at+chars[i],start+at+(i+1<chars.Length?chars[i+1]:part.Length),
                            new Rect(word.Box.Left+i*step,word.Box.Top,step,word.Box.Height)));
                }
                else runs.Add(new(start+at,start+next,word.Box));
            }
            Collect(start,first);
        }
        // Keep the OCR coordinates intact. Only rebase UTF-16 offsets after establishing reading order.
        private sealed record Part(int Start,int End,int First,int Limit,Rect Box);
        private readonly List<Part> parts=[];
        private void Collect(int start,int first)
        {
            Rect box=Rect.Empty;
            for(int i=first;i<runs.Count;i++){
                var r=runs[i];
                if(!box.IsEmpty&&r.Box.Left-box.Right>2.5*Math.Max(box.Height,r.Box.Height)){
                    int split=r.Start;
                    while(split>runs[i-1].End&&char.IsWhiteSpace(text[split-1]))split--;
                    parts.Add(new(start,split,first,i,box));
                    first=i;start=r.Start;box=Rect.Empty;
                }
                box.Union(r.Box);
            }
            parts.Add(new(start,text.Length,first,runs.Count,box));
        }

        private sealed class Row(Part first)
        {
            internal readonly List<Part> Items=[first];
            internal Rect Box=first.Box;
            internal void Add(Part item){Items.Add(item);Box.Union(item.Box);}
        }
        private static IEnumerable<Row> Lines(List<Part> block)
        {
            var bands=new List<List<Row>>();
            foreach(var part in block.OrderBy(p=>p.Box.Top+p.Box.Height/2)){
                if(bands.Count==0||!Aligned(bands[^1][0].Box,part.Box))bands.Add([]);
                bands[^1].Add(new(part));
            }
            foreach(var band in bands){
                band.Sort((a,b)=>a.Box.Left.CompareTo(b.Box.Left));
                int last=0;
                for(int i=1;i<band.Count;i++){
                    var a=band[last];var b=band[i];
                    if(b.Box.Left-a.Box.Right<=2.5*Math.Max(a.Box.Height,b.Box.Height))a.Add(b.Items[0]);
                    else band[++last]=b;
                }
                band.RemoveRange(last+1,band.Count-last-1);
            }
            // Traverse repeated columns vertically only while the same gutter remains clear.
            for(int i=0;i<bands.Count;){
                int end=i+1;
                var band=bands[i];
                if(band.Count>1){
                    while(end<bands.Count&&bands[end].Count==band.Count){
                        var next=bands[end];
                        bool match=true;
                        for(int j=0;j<band.Count;j++){
                            var a=band[j].Box;var b=next[j].Box;
                            if(Math.Abs(a.Left-b.Left)>Math.Max(a.Height,b.Height)||
                               (j>0&&Math.Max(band[j-1].Box.Right,next[j-1].Box.Right)>=Math.Min(a.Left,b.Left))){
                                match=false;break;
                            }
                        }
                        if(!match||next[0].Box.Top-bands[end-1][0].Box.Bottom>2*next[0].Box.Height)break;
                        end++;
                    }
                }
                for(int column=0;column<band.Count;column++)
                    for(int y=i;y<end;y++)yield return bands[y][column];
                i=end;
            }
        }
        private static bool Aligned(Rect a,Rect b)=>
            Math.Min(a.Bottom,b.Bottom)-Math.Max(a.Top,b.Top)>=0.55*Math.Min(a.Height,b.Height);
        private static bool ListStart(ReadOnlySpan<char> s)
        {
            if(s.IsEmpty)return false;
            if("•●○▪◆※-–—*①②③④⑤⑥⑦⑧⑨⑩".Contains(s[0]))return true;
            int i=s[0] is '(' or '（'?1:0;
            int start=i;
            while(i<s.Length&&(char.IsDigit(s[i])||"一二三四五六七八九十".Contains(s[i])))i++;
            return i>start&&i<s.Length&&".、．)）".Contains(s[i]);
        }
        private bool Wrap(Row previous,Row row,string source)
        {
            var a=previous.Box;var b=row.Box;
            double h=Math.Max(a.Height,b.Height);
            if(Math.Min(a.Height,b.Height)<0.68*h||b.Top-a.Bottom>1.15*h||b.Top<a.Bottom-0.25*h||
               a.Left-b.Left>2.3*h||b.Left-a.Left>0.65*h||a.Width<5.5*h||a.Width+2*h<b.Width)return false;
            var tail=previous.Items[^1];var head=row.Items[0];
            // Unlocated words at the boundary make the measured line width unreliable.
            var last=row.Items[^1];
            if(runs[tail.Limit-1].End!=tail.End||runs[head.First].Start!=head.Start||
               runs[last.Limit-1].End!=last.End)return false;
            var p=source.AsSpan(tail.Start,tail.End-tail.Start).TrimEnd();
            var q=source.AsSpan(head.Start,head.End-head.Start).TrimStart();
            if(p.IsEmpty||q.IsEmpty||ListStart(q)||"。！？；：.!?;:」』”".Contains(p[^1]))return false;
            return Han(p[^1])||Han(q[0])||p[^1] is '，' or '、'||ChinesePunctuation(q[0]);
        }
        internal SnipPage Build()
        {
            var source=text.ToString();
            var output=new StringBuilder(source.Length);
            var mapped=new List<SnipRun>(runs.Count);
            var block=new List<Part>();
            void Append(Part part,bool inline)
            {
                int begin=part.Start,end=part.End;
                if(inline){
                    while(begin<end&&char.IsWhiteSpace(source[begin]))begin++;
                    if(begin<end&&output.Length>0){
                        char l=output[^1],r=source[begin];
                        if(!char.IsWhiteSpace(l)&&!ChinesePunctuation(l)&&!ChinesePunctuation(r)&&
                            !(Han(l)&&Han(r))&&!",.;:!?)]".Contains(r)&&!"([".Contains(l))output.Append(' ');
                    }
                }
                int shift=output.Length-begin;
                output.Append(source,begin,end-begin);
                for(int i=part.First;i<part.Limit;i++){
                    var r=runs[i];
                    mapped.Add(new(r.Start+shift,r.End+shift,r.Box));
                }
                if(output.Length>65536)throw new NativeSnipOcr.Problem("文字过多，请缩小选区后重试。");
            }
            void Flush()
            {
                Row? previous=null;
                foreach(var row in Lines(block)){
                    bool wrap=previous!=null&&Wrap(previous,row,source);
                    if(output.Length>0&&!wrap)output.AppendLine();
                    foreach(var part in row.Items){Append(part,wrap);wrap=true;}
                    previous=row;
                }
                block.Clear();
            }
            foreach(var part in parts){
                if(!part.Box.IsEmpty){block.Add(part);continue;}
                Flush();
                if(output.Length>0)output.AppendLine();
                Append(part,false);
            }
            Flush();
            return new(output.ToString(),mapped);
        }
    }
}

internal sealed class NativeSnipOcrSelection(SnipPage page,SnipRect area,int margin)
{
    private readonly double left=area.X-margin,top=area.Y-margin;
    private int anchor=-1,focus=-1;
    private bool all;
    private DrawingGroup? markers;
    private readonly record struct Band(int First,int Last,Rect Box);
    private readonly List<Band> bands=BuildBands(page);
    // The Windows recognizer reports ink bounds. A full-width comma or period
    // can be only a few pixels high, with a large empty right bearing. Use the
    // neighboring text's line height for these marks, not the dot's height.
    private static bool InlineMark(SnipPage page,SnipRun run)=>
        run.End-run.Start==1&&char.IsPunctuation(page.Text[run.Start]);
    private static List<Band> BuildBands(SnipPage page)
    {
        var result=new List<Band>();
        for(int first=0;first<page.Runs.Count;){
            var box=page.Runs[first].Box;
            int next=first+1;
            for(;next<page.Runs.Count;next++){
                var prior=page.Runs[next-1];var run=page.Runs[next];
                var b=run.Box;
                if(b.Left<prior.Box.Left||run.Start<prior.End||
                   page.Text.AsSpan(prior.End,run.Start-prior.End).IndexOfAnyExcept(' ','\u00a0')>=0)break;
                double h=Math.Min(box.Height,b.Height);
                bool after=InlineMark(page,prior),mark=InlineMark(page,run);
                bool tiny=mark&&b.Height<box.Height*.75;
                bool leading=after&&next==first+1&&box.Height<b.Height*.75;
                if(tiny||leading){
                    Rect line=tiny?box:b, ink=tiny?b:box;
                    if(ink.Top<line.Top-.18*line.Height||ink.Bottom>line.Bottom+.2*line.Height||
                       ink.Bottom<=line.Top||ink.Top>=line.Bottom)break;
                    h=line.Height;
                }else if(Math.Abs(box.Bottom-b.Bottom)>h*.38||Math.Abs(box.Top-b.Top)>h*.55)break;
                if(b.Left-box.Right>h*(after||mark?1.12:.65))break;
                box.Union(b);
            }
            result.Add(new(first,next-1,box));
            first=next;
        }
        return result;
    }
    internal bool Dragging {get;private set;}
    internal bool HasSelection=>anchor>=0;
    internal string Text=>page.Text;
    internal string Selected=>all?page.Text:HasSelection?page.Text[page.Runs[Math.Min(anchor,focus)].Start..page.Runs[Math.Max(anchor,focus)].End]:"";
    private int Hit(SnipPoint point,bool nearest)
    {
        var p=new Point(point.X-left,point.Y-top);
        int hit=-1;
        double best=double.MaxValue;
        for(int i=0;i<page.Runs.Count;i++){
            var box=page.Runs[i].Box;
            if(box.Contains(p))return i;
            if(!nearest)continue;
            double dx=Math.Clamp(p.X,box.Left,box.Right)-p.X,dy=Math.Clamp(p.Y,box.Top,box.Bottom)-p.Y;
            double distance=dx*dx+dy*dy*4;
            if(distance<best){best=distance;hit=i;}
        }
        // Only the small gap inside a continuous line can extend a direct hit.
        if(!nearest)foreach(var band in bands){
            if(!band.Box.Contains(p))continue;
            for(int i=band.First;i<band.Last;i++)
                if(p.X<(page.Runs[i].Box.Right+page.Runs[i+1].Box.Left)/2)return i;
            return band.Last;
        }
        return hit;
    }
    internal void Begin(SnipPoint p){all=false;focus=anchor=Hit(p,false);Dragging=anchor>=0;}
    internal bool Move(SnipPoint p)
    {
        if(!Dragging)return false;
        int next=Hit(p,true);
        if(next==focus)return false;
        focus=next;return true;
    }
    internal void End()=>Dragging=false;
    internal void CancelDrag(){Dragging=false;all=false;focus=anchor=-1;}
    internal void Extend(int direction,bool extend)
    {
        if(page.Runs.Count==0)return;
        all=false;focus=Math.Clamp(focus+direction,0,page.Runs.Count-1);
        if(anchor<0||!extend)anchor=focus;
    }
    internal void All(){if(page.Runs.Count>0){all=true;anchor=0;focus=page.Runs.Count-1;}}
    private static readonly Brush highlight=NativeSnipRenderer.Brush(0x68ffffff),selected=NativeSnipRenderer.Brush(0x8070a6ff);
    private readonly Pen outline=new(NativeSnipRenderer.Brush(0xff176dd6),1);
    private DrawingGroup BuildMarkers()
    {
        var group=new DrawingGroup();
        using(var dc=group.Open())
        {
            var boxes=new StreamGeometry{FillRule=FillRule.Nonzero};
            using(var path=boxes.Open())
                foreach(var band in bands){
                    var r=band.Box;
                    double d=Math.Min(4,Math.Min(r.Width,r.Height)*.24);
                    path.BeginFigure(new(r.Left+d,r.Top),true,true);
                    path.LineTo(new(r.Right-d,r.Top),false,false);
                    path.QuadraticBezierTo(r.TopRight,new(r.Right,r.Top+d),false,false);
                    path.LineTo(new(r.Right,r.Bottom-d),false,false);
                    path.QuadraticBezierTo(r.BottomRight,new(r.Right-d,r.Bottom),false,false);
                    path.LineTo(new(r.Left+d,r.Bottom),false,false);
                    path.QuadraticBezierTo(r.BottomLeft,new(r.Left,r.Bottom-d),false,false);
                    path.LineTo(new(r.Left,r.Top+d),false,false);
                    path.QuadraticBezierTo(r.TopLeft,new(r.Left+d,r.Top),false,false);
                }
            var mask=new RectangleGeometry(new Rect(area.X-left,area.Y-top,area.Width,area.Height));
            dc.DrawGeometry(NativeSnipRenderer.Brush(0x600e1a2b),null,new CombinedGeometry(GeometryCombineMode.Exclude,mask,boxes));
            dc.DrawGeometry(highlight,null,boxes);
        }
        group.Freeze();
        return group;
    }
    internal void Paint(DrawingContext dc)
    {
        if(page.Runs.Count==0)return;
        dc.PushTransform(new TranslateTransform(left,top));
        dc.DrawDrawing(markers??=BuildMarkers());
        if(HasSelection){
            int start=Math.Min(anchor,focus),end=Math.Max(anchor,focus);
            foreach(var band in bands){
                if(band.Last<start)continue;
                if(band.First>end)break;
                var r=band.Box;
                if(start>band.First)r=new Rect(new Point(page.Runs[start].Box.Left,r.Top),r.BottomRight);
                if(end<band.Last)r.Width=page.Runs[end].Box.Right-r.Left;
                dc.DrawRoundedRectangle(selected,outline,r,3,3);
            }
        }
        dc.Pop();
    }
}
