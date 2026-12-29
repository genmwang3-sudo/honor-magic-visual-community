using System.Text;
using System.Text.RegularExpressions;

namespace MagicCommunity;

internal static class ChinesePinyin
{
    // GB2312 level-1 Chinese characters are ordered strictly by pinyin syllable.
    private static readonly (int Code, string Pinyin)[] Boundaries =
    [
        (0xB0A1, "a"), (0xB0A3, "ai"), (0xB0B0, "an"), (0xB0B9, "ang"), (0xB0BC, "ao"),
        (0xB0C5, "ba"), (0xB0D7, "bai"), (0xB0DF, "ban"), (0xB0EE, "bang"), (0xB0FA, "bao"),
        (0xB1AD, "bei"), (0xB1BC, "ben"), (0xB1C0, "beng"), (0xB1C6, "bi"), (0xB1DE, "bian"),
        (0xB1EA, "biao"), (0xB1EE, "bie"), (0xB1F2, "bin"), (0xB1F8, "bing"), (0xB2A3, "bo"),
        (0xB2B8, "bu"), (0xB2C1, "ca"), (0xB2C2, "cai"), (0xB2CD, "can"), (0xB2D4, "cang"),
        (0xB2D9, "cao"), (0xB2DE, "ce"), (0xB2E3, "ceng"), (0xB2E5, "cha"), (0xB2F0, "chai"),
        (0xB2F3, "chan"), (0xB2FD, "chang"), (0xB3AC, "chao"), (0xB3B5, "che"), (0xB3BB, "chen"),
        (0xB3C5, "cheng"), (0xB3D4, "chi"), (0xB3E4, "chong"), (0xB3E9, "chou"), (0xB3F5, "chu"),
        (0xB4A7, "chuai"), (0xB4A8, "chuan"), (0xB4AF, "chuang"), (0xB4B5, "chui"), (0xB4BA, "chun"),
        (0xB4C1, "chuo"), (0xB4C3, "ci"), (0xB4CF, "cong"), (0xB4D5, "cou"), (0xB4D6, "cu"),
        (0xB4DA, "cuan"), (0xB4DD, "cui"), (0xB4E5, "cun"), (0xB4E8, "cuo"), (0xB4EE, "da"),
        (0xB4F4, "dai"), (0xB5A2, "dan"), (0xB5B1, "dang"), (0xB5B6, "dao"), (0xB5C2, "de"),
        (0xB5C5, "deng"), (0xB5CC, "di"), (0xB5DF, "dian"), (0xB5EF, "diao"), (0xB5F8, "die"),
        (0xB6A1, "ding"), (0xB6AA, "diu"), (0xB6AB, "dong"), (0xB6B5, "dou"), (0xB6BC, "du"),
        (0xB6CB, "duan"), (0xB6D1, "dui"), (0xB6D5, "dun"), (0xB6DE, "duo"), (0xB6EA, "e"),
        (0xB6F7, "en"), (0xB6F8, "er"), (0xB7A2, "fa"), (0xB7AA, "fan"), (0xB7BB, "fang"),
        (0xB7C6, "fei"), (0xB7D2, "fen"), (0xB7E1, "feng"), (0xB7F0, "fo"), (0xB7F1, "fou"),
        (0xB7F2, "fu"), (0xB8C1, "ga"), (0xB8C3, "gai"), (0xB8C9, "gan"), (0xB8D4, "gang"),
        (0xB8DD, "gao"), (0xB8E7, "ge"), (0xB8F8, "gei"), (0xB8F9, "gen"), (0xB8FB, "geng"),
        (0xB9A4, "gong"), (0xB9B3, "gou"), (0xB9BC, "gu"), (0xB9CE, "gua"), (0xB9D4, "guai"),
        (0xB9D7, "guan"), (0xB9E2, "guang"), (0xB9E5, "gui"), (0xB9F5, "gun"), (0xB9F8, "guo"),
        (0xB9FE, "ha"), (0xBAA1, "hai"), (0xBAA8, "han"), (0xBABB, "hang"), (0xBABE, "hao"),
        (0xBAC7, "he"), (0xBAD9, "hei"), (0xBADB, "hen"), (0xBADF, "heng"), (0xBAE4, "hong"),
        (0xBAED, "hou"), (0xBAF4, "hu"), (0xBBA8, "hua"), (0xBBB1, "huai"), (0xBBB6, "huan"),
        (0xBBC4, "huang"), (0xBBD2, "hui"), (0xBBE7, "hun"), (0xBBED, "huo"), (0xBBF7, "ji"),
        (0xBCCE, "jia"), (0xBCDF, "jian"), (0xBDA9, "jiang"), (0xBDB6, "jiao"), (0xBDD2, "jie"),
        (0xBDED, "jin"), (0xBEA3, "jing"), (0xBEB8, "jiong"), (0xBEBA, "jiu"), (0xBECB, "ju"),
        (0xBEE4, "juan"), (0xBEEB, "jue"), (0xBEF5, "jun"), (0xBFA2, "ka"), (0xBFA6, "kai"),
        (0xBFAB, "kan"), (0xBFB1, "kang"), (0xBFB8, "kao"), (0xBFBC, "ke"), (0xBFCB, "ken"),
        (0xBFCF, "keng"), (0xBFD1, "kong"), (0xBFD5, "kou"), (0xBFD9, "ku"), (0xBFE0, "kua"),
        (0xBFE5, "kuai"), (0xBFE9, "kuan"), (0xBFEB, "kuang"), (0xBFF3, "kui"), (0xBFFE, "kun"),
        (0xC0A4, "kuo"), (0xC0A8, "la"), (0xC0AC, "lai"), (0xC0AF, "lan"), (0xC0BE, "lang"),
        (0xC0C5, "lao"), (0xC0CE, "le"), (0xC0D0, "lei"), (0xC0DB, "leng"), (0xC0DE, "li"),
        (0xC1A1, "lia"), (0xC1A2, "lian"), (0xC1B0, "liang"), (0xC1BB, "liao"), (0xC1C8, "lie"),
        (0xC1CD, "lin"), (0xC1D9, "ling"), (0xC1E7, "liu"), (0xC1F2, "long"), (0xC1FB, "lou"),
        (0xC2A3, "lu"), (0xC2B7, "lv"), (0xC2C5, "luan"), (0xC2CB, "lue"), (0xC2CD, "lun"),
        (0xC2D4, "luo"), (0xC2E0, "ma"), (0xC2E9, "mai"), (0xC2EF, "man"), (0xC2F8, "mang"),
        (0xC2FE, "mao"), (0xC3AC, "me"), (0xC3AD, "mei"), (0xC3BD, "men"), (0xC3C0, "meng"),
        (0xC3C8, "mi"), (0xC3D6, "mian"), (0xC3DF, "miao"), (0xC3E7, "mie"), (0xC3E9, "min"),
        (0xC3EF, "ming"), (0xC3F5, "miu"), (0xC3F6, "mo"), (0xC4A9, "mou"), (0xC4AC, "mu"),
        (0xC4BB, "na"), (0xC4C2, "nai"), (0xC4C7, "nan"), (0xC4CA, "nang"), (0xC4CB, "nao"),
        (0xC4D0, "ne"), (0xC4D1, "nei"), (0xC4D3, "nen"), (0xC4D4, "neng"), (0xC4D5, "ni"),
        (0xC4E0, "nian"), (0xC4E7, "niang"), (0xC4E9, "niao"), (0xC4EB, "nie"), (0xC4F2, "nin"),
        (0xC4F3, "ning"), (0xC4F9, "niu"), (0xC4FD, "nong"), (0xC5A3, "nu"), (0xC5A6, "nv"),
        (0xC5A7, "nuan"), (0xC5A8, "nue"), (0xC5AA, "nuo"), (0xC5AE, "o"), (0xC5AF, "ou"),
        (0xC5B6, "pa"), (0xC5BC, "pai"), (0xC5C2, "pan"), (0xC5CA, "pang"), (0xC5CF, "pao"),
        (0xC5D6, "pei"), (0xC5DF, "pen"), (0xC5E1, "peng"), (0xC5EF, "pi"), (0xC6A2, "pian"),
        (0xC6A6, "piao"), (0xC6AA, "pie"), (0xC6AC, "pin"), (0xC6B1, "ping"), (0xC6BA, "po"),
        (0xC6C3, "pu"), (0xC6D2, "qi"), (0xC6F6, "qia"), (0xC6F9, "qian"), (0xC7B1, "qiang"),
        (0xC7B9, "qiao"), (0xC7C8, "qie"), (0xC7CD, "qin"), (0xC7D8, "qing"), (0xC7E5, "qiong"),
        (0xC7E7, "qiu"), (0xC7EF, "qu"), (0xC7FC, "quan"), (0xC8A9, "que"), (0xC8B1, "qun"),
        (0xC8B3, "ran"), (0xC8B7, "rang"), (0xC8BC, "rao"), (0xC8BF, "re"), (0xC8C1, "ren"),
        (0xC8CB, "reng"), (0xC8CD, "ri"), (0xC8CE, "rong"), (0xC8D8, "rou"), (0xC8DB, "ru"),
        (0xC8E5, "ruan"), (0xC8E7, "rui"), (0xC8EA, "run"), (0xC8EC, "ruo"), (0xC8EE, "sa"),
        (0xC8F1, "sai"), (0xC8F5, "san"), (0xC8F9, "sang"), (0xC8FC, "sao"), (0xC9A2, "se"),
        (0xC9A5, "sen"), (0xC9A6, "seng"), (0xC9A7, "sha"), (0xC9B0, "shai"), (0xC9B2, "shan"),
        (0xC9C2, "shang"), (0xC9CA, "shao"), (0xC9D5, "she"), (0xC9E1, "shen"), (0xC9F1, "sheng"),
        (0xC9FC, "shi"), (0xCACA, "shou"), (0xCAD4, "shu"), (0xCAF5, "shua"), (0xCAF7, "shuai"),
        (0xCAFB, "shuan"), (0xCAFD, "shuang"), (0xCBA2, "shui"), (0xCBA6, "shun"), (0xCBAA, "shuo"),
        (0xCBAE, "si"), (0xCBBE, "song"), (0xCBC6, "sou"), (0xCBC9, "su"), (0xCBD5, "suan"),
        (0xCBD8, "sui"), (0xCBE3, "sun"), (0xCBE6, "suo"), (0xCBEE, "ta"), (0xCBF7, "tai"),
        (0xCCA2, "tan"), (0xCCB4, "tang"), (0xCCC1, "tao"), (0xCCCC, "te"), (0xCCCD, "teng"),
        (0xCCD1, "ti"), (0xCCE0, "tian"), (0xCCE8, "tiao"), (0xCCED, "tie"), (0xCCF0, "ting"),
        (0xCCFA, "tong"), (0xCDAB, "tou"), (0xCDAF, "tu"), (0xCDBA, "tuan"), (0xCDBC, "tui"),
        (0xCDC2, "tun"), (0xCDC5, "tuo"), (0xCDD0, "wa"), (0xCDD7, "wai"), (0xCDD9, "wan"),
        (0xCDEA, "wang"), (0xCDF4, "wei"), (0xCEB7, "wen"), (0xCEC1, "weng"), (0xCEC4, "wo"),
        (0xCECD, "wu"), (0xCEE8, "xi"), (0xCFAD, "xia"), (0xCFBA, "xian"), (0xCFD4, "xiang"),
        (0xCFE8, "xiao"), (0xD0A1, "xie"), (0xD0B6, "xin"), (0xD0C0, "xing"), (0xD0CF, "xiong"),
        (0xD0D6, "xiu"), (0xD0DF, "xu"), (0xD0F2, "xuan"), (0xD0FC, "xue"), (0xD1A4, "xun"),
        (0xD1B2, "ya"), (0xD1C2, "yan"), (0xD1E3, "yang"), (0xD1F4, "yao"), (0xD2A5, "ye"),
        (0xD2B4, "yi"), (0xD2E9, "yin"), (0xD2F9, "ying"), (0xD3AB, "yo"), (0xD3AC, "yong"),
        (0xD3BB, "you"), (0xD3D0, "yu"), (0xD3FC, "yuan"), (0xD4B2, "yue"), (0xD4BC, "yun"),
        (0xD4C8, "za"), (0xD4CB, "zai"), (0xD4D2, "zan"), (0xD4D6, "zang"), (0xD4D9, "zao"),
        (0xD4E7, "ze"), (0xD4EB, "zei"), (0xD4EC, "zen"), (0xD4ED, "zeng"), (0xD4F1, "zha"),
        (0xD4FF, "zhai"), (0xD5A7, "zhan"), (0xD5B8, "zhang"), (0xD5C7, "zhao"), (0xD5D1, "zhe"),
        (0xD5DB, "zhen"), (0xD5EB, "zheng"), (0xD5FA, "zhi"), (0xD6C5, "zhong"), (0xD6D0, "zhou"),
        (0xD6DE, "zhu"), (0xD6F8, "zhua"), (0xD6FA, "zhuai"), (0xD6FB, "zhuan"), (0xD7A3, "zhuang"),
        (0xD7AA, "zhui"), (0xD7B0, "zhun"), (0xD7B2, "zhuo"), (0xD7BD, "zi"), (0xD7CC, "zong"),
        (0xD7D3, "zou"), (0xD7D7, "zu"), (0xD7DF, "zuan"), (0xD7E1, "zui"), (0xD7E5, "zun"),
        (0xD7E7, "zuo")
    ];

    // Overrides for common app/tool characters outside GB2312 level-1 or frequently mis-mapped.
    private static readonly Dictionary<char, string> Overrides = new()
    {
        ['哔'] = "bi", ['哩'] = "li", ['钉'] = "ding", ['搜'] = "sou", ['狗'] = "gou",
        ['讯'] = "xun", ['腾'] = "teng", ['易'] = "yi", ['抖'] = "dou", ['映'] = "ying",
        ['剪'] = "jian", ['酷'] = "ku", ['夸'] = "kua", ['克'] = "ke", ['视'] = "shi",
        ['频'] = "pin", ['微'] = "wei", ['信'] = "xin", ['企'] = "qi", ['业'] = "ye",
        ['浏'] = "liu", ['览'] = "lan", ['器'] = "qi", ['计'] = "ji", ['算'] = "suan",
        ['终'] = "zhong", ['端'] = "duan", ['记'] = "ji", ['事'] = "shi", ['本'] = "ben",
        ['控'] = "kong", ['制'] = "zhi", ['台'] = "tai", ['设'] = "she", ['置'] = "zhi",
        ['管'] = "guan", ['理'] = "li", ['任'] = "ren", ['务'] = "wu", ['资'] = "zi",
        ['源'] = "yuan", ['文'] = "wen", ['件'] = "jian", ['夹'] = "jia", ['网'] = "wang",
        ['盘'] = "pan", ['百'] = "bai", ['度'] = "du", ['音'] = "yin", ['乐'] = "yue",
        ['云'] = "yun", ['笔'] = "bi", ['邮'] = "you", ['箱'] = "xiang", ['输'] = "shu",
        ['入'] = "ru", ['法'] = "fa", ['截'] = "jie", ['图'] = "tu", ['录'] = "lu",
        ['屏'] = "ping", ['解'] = "jie", ['压'] = "ya", ['缩'] = "suo", ['杀'] = "sha",
        ['毒'] = "du", ['火'] = "huo", ['狐'] = "hu", ['谷'] = "gu", ['歌'] = "ge",
        ['极'] = "ji", ['速'] = "su", ['版'] = "ban", ['雷'] = "lei", ['电'] = "dian",
        ['脑'] = "nao", ['家'] = "jia", ['飞'] = "fei", ['书'] = "shu", ['语'] = "yu",
        ['雀'] = "que", ['喜'] = "xi", ['马'] = "ma", ['拉'] = "la", ['雅'] = "ya",
        ['知'] = "zhi", ['乎'] = "hu", ['博'] = "bo", ['小'] = "xiao", ['红'] = "hong",
        ['闲'] = "xian", ['鱼'] = "yu", ['淘'] = "tao", ['宝'] = "bao", ['京'] = "jing",
        ['东'] = "dong", ['爱'] = "ai", ['奇'] = "qi", ['艺'] = "yi", ['优'] = "you",
        ['芒'] = "mang", ['果'] = "guo", ['画'] = "hua", ['板'] = "ban", ['便'] = "bian",
        ['签'] = "qian", ['闹'] = "nao", ['钟'] = "zhong", ['历'] = "li", ['天'] = "tian",
        ['气'] = "qi", ['相'] = "xiang", ['机'] = "ji", ['册'] = "ce", ['播'] = "bo",
        ['放'] = "fang", ['向'] = "xiang", ['葵'] = "kui", ['远'] = "yuan", ['程'] = "cheng",
        ['桌'] = "zhuo", ['面'] = "mian", ['清'] = "qing", ['助'] = "zhu", ['手'] = "shou",
        ['商'] = "shang", ['店'] = "dian", ['软'] = "ruan", ['更'] = "geng", ['新'] = "xin",
        ['荣'] = "rong", ['耀'] = "yao", ['界'] = "jie", ['社'] = "she", ['区'] = "qu",
        ['智'] = "zhi", ['能'] = "neng", ['模'] = "mo", ['型'] = "xing", ['翻'] = "fan",
        ['译'] = "yi", ['词'] = "ci", ['典'] = "dian", ['有'] = "you", ['道'] = "dao",
        ['金'] = "jin", ['山'] = "shan", ['档'] = "dang", ['表'] = "biao", ['格'] = "ge",
        ['演'] = "yan", ['示'] = "shi", ['读'] = "du", ['写'] = "xie", ['编'] = "bian",
        ['辑'] = "ji", ['开'] = "kai", ['发'] = "fa", ['测'] = "ce", ['试'] = "shi",
        ['调'] = "diao", ['代'] = "dai", ['码'] = "ma", ['库'] = "ku", ['系'] = "xi",
        ['统'] = "tong", ['工'] = "gong", ['具'] = "ju", ['加'] = "jia", ['载'] = "zai",
        ['下'] = "xia", ['上'] = "shang", ['传'] = "chuan", ['备'] = "bei", ['份'] = "fen",
        ['恢'] = "hui", ['复'] = "fu", ['导'] = "dao", ['出'] = "chu", ['命'] = "ming",
        ['令'] = "ling", ['行'] = "hang", ['索'] = "suo", ['查'] = "cha", ['看'] = "kan",
        ['回'] = "hui", ['收'] = "shou", ['站'] = "zhan", ['此'] = "ci", ['耳'] = "er",
        ['降'] = "jiang", ['噪'] = "zao", ['高'] = "gao", ['级'] = "ji", ['隐'] = "yin",
        ['私'] = "si", ['安'] = "an", ['全'] = "quan", ['卫'] = "wei", ['士'] = "shi",
        ['守'] = "shou", ['护'] = "hu", ['墙'] = "qiang", ['锁'] = "suo", ['定'] = "ding",
        ['睡'] = "shui", ['眠'] = "mian", ['重'] = "chong", ['启'] = "qi", ['关'] = "guan"
    };

    private static readonly Lazy<Encoding?> Gb2312 = new(() =>
    {
        try
        {
            Encoding.RegisterProvider(CodePagesEncodingProvider.Instance);
            return Encoding.GetEncoding(936);
        }
        catch { return null; }
    });

    internal static (string Full, string Initials) ToPinyin(string text)
    {
        if (string.IsNullOrEmpty(text)) return ("", "");
        var full = new StringBuilder(text.Length * 3);
        var initials = new StringBuilder(text.Length);
        bool prevWasSep = true;
        foreach (char ch in text)
        {
            if (char.IsAsciiLetterOrDigit(ch))
            {
                char lower = char.ToLowerInvariant(ch);
                full.Append(lower);
                if (prevWasSep) initials.Append(lower);
                prevWasSep = false;
                continue;
            }
            if (char.IsWhiteSpace(ch) || ch is '-' or '_' or '.' or '/' or '\\')
            {
                prevWasSep = true;
                continue;
            }
            string? py = CharPinyin(ch);
            if (!string.IsNullOrEmpty(py))
            {
                full.Append(py);
                initials.Append(py[0]);
                prevWasSep = true;
            }
            else
            {
                full.Append(char.ToLowerInvariant(ch));
                prevWasSep = true;
            }
        }
        return (full.ToString(), initials.ToString());
    }

    private static string? CharPinyin(char ch)
    {
        if (Overrides.TryGetValue(ch, out string? mapped)) return mapped;
        if (ch is < '\u4E00' or > '\u9FA5') return null;
        var enc = Gb2312.Value;
        if (enc is null) return null;
        Span<byte> bytes = stackalloc byte[4];
        int written = enc.GetBytes([ch], bytes);
        if (written != 2) return null;
        int code = (bytes[0] << 8) | bytes[1];
        if (code < 0xB0A1 || code > 0xD7F9) return null;
        int lo = 0, hi = Boundaries.Length - 1, best = 0;
        while (lo <= hi)
        {
            int mid = (lo + hi) >> 1;
            if (Boundaries[mid].Code <= code) { best = mid; lo = mid + 1; }
            else hi = mid - 1;
        }
        return Boundaries[best].Pinyin;
    }

    internal static Regex? TryParseRegex(string query)
    {
        if (query.Length < 2 || query[0] != '/') return null;
        int lastSlash = query.LastIndexOf('/');
        if (lastSlash <= 0) return null;
        string pattern = query[1..lastSlash];
        string flags = lastSlash + 1 < query.Length ? query[(lastSlash + 1)..] : "";
        if (pattern.Length == 0) return null;
        var options = RegexOptions.CultureInvariant;
        if (!flags.Contains('s') && (flags.Length == 0 || flags.Contains('i'))) options |= RegexOptions.IgnoreCase;
        try { return new Regex(pattern, options, TimeSpan.FromMilliseconds(100)); }
        catch (ArgumentException) { return null; }
    }

    internal static int Score(string query, string name, string fullPinyin, string initials, string secondary = "")
    {
        string q = query.Trim();
        if (q.Length == 0) return 1;
        if (q[0] == '/' && q.LastIndexOf('/') > 0)
        {
            var regex = TryParseRegex(q);
            if (regex is null) return 0;
            try
            {
                if (regex.IsMatch(name)) return 1000;
                if (secondary.Length > 0 && regex.IsMatch(secondary)) return 700;
                if (regex.IsMatch(fullPinyin)) return 600;
                return 0;
            }
            catch (RegexMatchTimeoutException) { return 0; }
        }

        string ql = q.ToLowerInvariant();
        string nl = name.ToLowerInvariant();
        if (nl == ql) return 2000;
        if (nl.StartsWith(ql, StringComparison.Ordinal)) return 1600 - Math.Min(200, nl.Length);
        int sub = nl.IndexOf(ql, StringComparison.Ordinal);
        if (sub >= 0) return 1200 - Math.Min(200, sub * 4);

        string qCompact = ql.Replace(" ", "");
        if (initials.Length > 0)
        {
            if (initials.Equals(qCompact, StringComparison.Ordinal)) return 1100;
            if (initials.StartsWith(qCompact, StringComparison.Ordinal)) return 950 - Math.Min(150, initials.Length);
            int iIdx = initials.IndexOf(qCompact, StringComparison.Ordinal);
            if (iIdx >= 0) return 800 - Math.Min(100, iIdx * 5);
        }
        if (fullPinyin.Length > 0)
        {
            if (fullPinyin.StartsWith(qCompact, StringComparison.Ordinal)) return 900 - Math.Min(150, fullPinyin.Length);
            int pIdx = fullPinyin.IndexOf(qCompact, StringComparison.Ordinal);
            if (pIdx >= 0) return 700 - Math.Min(120, pIdx * 2);
        }
        if (secondary.Length > 0 && secondary.Contains(ql, StringComparison.OrdinalIgnoreCase)) return 500;
        return SubsequenceMatch(qCompact, initials) ? 420 : SubsequenceMatch(qCompact, fullPinyin) ? 350 : 0;
    }

    private static bool SubsequenceMatch(string needle, string haystack)
    {
        if (needle.Length < 2 || haystack.Length == 0) return false;
        int i = 0;
        foreach (char ch in haystack)
        {
            if (ch == needle[i])
            {
                i++;
                if (i == needle.Length) return true;
            }
        }
        return false;
    }
}
