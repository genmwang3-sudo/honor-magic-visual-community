package lab.magiccalendar;

import java.nio.charset.StandardCharsets;
import java.util.regex.Pattern;

/** Shared only as metadata between the paired service and the foreground clipboard UI. */
final class ClipboardLease {
    static final long TTL = 60_000;
    private static final Pattern ID = Pattern.compile("[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}");
    static boolean id(String value) { return value != null && ID.matcher(value).matches(); }
    static boolean plain(String text) {
        if (text == null || text.isEmpty() || text.length() > 4096) return false;
        for (int offset = 0; offset < text.length();) {
            int c = text.codePointAt(offset);
            if (c >= 0xd800 && c <= 0xdfff || c == 127 || c < 32 && c != 9 && c != 10 && c != 13) return false;
            offset += Character.charCount(c);
        }
        return text.getBytes(StandardCharsets.UTF_8).length <= 4096;
    }
    static boolean fresh(long copied, long floor, long now) {
        return copied > floor && copied <= now && now - copied < TTL;
    }

    static final class Active {
        final String binding, link, epoch;
        final long since;
        private long sequence, copiedAt;
        Active(String binding, String link, String epoch, long since) {
            this.binding=binding; this.link=link; this.epoch=epoch; this.since=since;
        }
        synchronized long copiedAt() { return copiedAt; }
        synchronized void sent(long stamp) { copiedAt=Math.max(copiedAt,stamp); }
        synchronized long next() { return ++sequence; }
    }
    private String binding="", link="", pending="";
    private boolean supported, pcOn;
    private Active active;
    synchronized void connect(String owner, String token) {
        binding=owner; link=token; active=null; pending=""; supported=false; pcOn=false;
    }
    synchronized boolean update(String owner,String token,boolean allowed,String epoch,String item,long now) {
        if (owner==null || !owner.equals(binding) || !id(token) || !token.equals(link)) return false;
        supported=true; pcOn=allowed;
        if (!allowed || !id(epoch)) active=null;
        else if (active==null || !epoch.equals(active.epoch)) active=new Active(owner,token,epoch,now);
        pending=active!=null && id(item)?item:"";
        return true;
    }
    synchronized boolean disconnect(String owner,String token) {
        if (owner==null || !owner.equals(binding) || !link.equals(token)) return false;
        connect("",""); return true;
    }
    synchronized void disable(String owner) {
        if (binding.equals(owner)) { active=null; pending=""; }
    }
    synchronized Active active(String owner) { return binding.equals(owner)?active:null; }
    synchronized String pending(Active candidate) { return candidate!=null && candidate==active?pending:""; }
    synchronized String status(String owner) {
        if (!binding.equals(owner) || link.isEmpty()) return "等待已配对电脑上线，请开启后台接收";
        if (!supported) return "等待电脑支持剪贴板同步";
        if (!pcOn) return "请在电脑的这台手机旁开启剪贴板同步";
        return active==null?"等待两端就绪":pending.isEmpty()?"已连接 · 同步新复制的纯文本":"电脑有新文本";
    }
}
