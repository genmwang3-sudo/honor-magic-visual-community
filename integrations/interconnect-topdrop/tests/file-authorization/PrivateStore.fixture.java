package lab.magiccalendar;
import android.content.Context;
import org.json.JSONObject;
import java.util.*;
/** In-memory encrypted-file boundary; actual save/load/CAS qualification methods are inserted verbatim. */
final class PrivateStore {
    private static final Object PAIR_LOCK=new Object();
    static final Map<String,Memory> memories=new HashMap<>();
    static final class Memory{JSONObject raw;final Map<String,byte[]> files=new HashMap<>();Runnable beforeClear=()->{};java.util.function.BiConsumer<String,byte[]> onWrite=(name,raw)->{};}
    final Memory memory;
    PrivateStore(Context context){synchronized(memories){memory=memories.computeIfAbsent(context.getFilesDir().getAbsolutePath(),key->new Memory());}}
    void fixtureSeedRaw(JSONObject pair){synchronized(PAIR_LOCK){memory.raw=copy(pair);}}
    JSONObject fixtureRaw(){synchronized(PAIR_LOCK){return copy(memory.raw);}}
    private static JSONObject copy(JSONObject value){return value==null?null:new JSONObject(value.toString());}
    private JSONObject loadPairRaw(){return copy(memory.raw);}
    private void savePairRaw(JSONObject value){if(value.optBoolean("cleared",false))memory.beforeClear.run();memory.raw=copy(value);}
    byte[] read(String name){synchronized(PAIR_LOCK){byte[] value=memory.files.get(name);return value==null?null:value.clone();}}
    void write(String name,byte[] value){synchronized(PAIR_LOCK){memory.files.put(name,value.clone());memory.onWrite.accept(name,value.clone());}}
@@STORE_PAIR@@
}
