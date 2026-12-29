package android.content.pm;

import android.content.Context;
import android.content.Intent;
import android.graphics.drawable.Icon;
import java.util.Set;

public final class ShortcutInfo {
    final String id;
    public boolean dynamic,pinned,longLived,enabled=true;
    public CharSequence label,description;
    public int rank=-1;
    public Set<String> categories;
    public Icon icon;
    public Intent intent;
    ShortcutInfo(String id){this.id=id;}
    public String getId(){return id;}
    public boolean isEnabled(){return enabled;}
    public boolean isDynamic(){return dynamic;}

    public static final class Builder {
        final ShortcutInfo s;
        public Builder(Context context,String id){s=new ShortcutInfo(id);}
        public Builder setShortLabel(CharSequence label){s.label=label;return this;}
        public Builder setLongLabel(CharSequence label){s.description=label;return this;}
        public Builder setIcon(Icon icon){s.icon=icon;return this;}
        public Builder setIntent(Intent files){s.intent=files;return this;}
        public Builder setLongLived(boolean value){s.longLived=value;return this;}
        public Builder setRank(int rank){s.rank=rank;return this;}
        public Builder setCategories(Set<String> categories){s.categories=categories;return this;}
        public ShortcutInfo build(){return s;}
    }
}
