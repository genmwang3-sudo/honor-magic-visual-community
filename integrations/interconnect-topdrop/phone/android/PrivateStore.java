package lab.magiccalendar;

import android.content.Context;
import android.security.keystore.KeyGenParameterSpec;
import android.security.keystore.KeyProperties;
import android.util.AtomicFile;
import java.io.File;
import java.io.FileOutputStream;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.security.KeyStore;
import javax.crypto.Cipher;
import javax.crypto.KeyGenerator;
import javax.crypto.SecretKey;
import javax.crypto.spec.GCMParameterSpec;
import org.json.JSONObject;

final class PrivateStore {
    private static final Object PAIR_LOCK=new Object();
    private final Context context;
    PrivateStore(Context context) { this.context = context; }
    private SecretKey key() throws Exception {
        KeyStore store=KeyStore.getInstance("AndroidKeyStore"); store.load(null);
        String alias="magic-calendar-lab-pair-v1";
        if (store.containsAlias(alias)) return (SecretKey)store.getKey(alias,null);
        KeyGenerator generator=KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES,"AndroidKeyStore");
        generator.init(new KeyGenParameterSpec.Builder(alias, KeyProperties.PURPOSE_ENCRYPT|KeyProperties.PURPOSE_DECRYPT)
            .setBlockModes(KeyProperties.BLOCK_MODE_GCM).setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE).build());
        return generator.generateKey();
    }
    void savePair(JSONObject pair) throws Exception {
        synchronized(PAIR_LOCK){
            JSONObject previous=loadPairRaw();JSONObject next=new JSONObject(pair.toString());
            long revision=previous==null?0:previous.optLong("transportRevision",0);
            next.put("transportRevision",Math.addExact(revision,1)).put("legacyJobsAllowed",false);
            if(!next.optBoolean("cleared",false)){
                next.put("stableBinding",PeerTrust.legacyBinding(next.getString("endpoint"),next.getString("pin"),next.getString("token")))
                    .put("legacyEndpoint",next.getString("endpoint")).put("legacyPin",next.getString("pin"));
            }
            savePairRaw(next);
        }
    }
    void clearPair() throws Exception {savePair(new JSONObject().put("cleared",true));}
    JSONObject loadPair() throws Exception {synchronized(PAIR_LOCK){
        JSONObject pair=loadPairRaw();if(pair==null||pair.optBoolean("cleared",false))return null;
        if(!pair.has("transportRevision"))pair.put("stableBinding",PeerTrust.legacyBinding(pair.getString("endpoint"),pair.getString("pin"),pair.getString("token"))).put("legacyJobsAllowed",true);
        return pair;
    }}
    JSONObject compareAndSetTransport(String expectedBinding,long expectedRevision,String endpoint,String peerId,String leafPin)throws Exception{
        PeerTrust.endpoint(endpoint);if(!PeerTrust.hex64(peerId)||!PeerTrust.hex64(leafPin))throw new IllegalArgumentException("电脑信任信息无效");
        synchronized(PAIR_LOCK){
            JSONObject current=loadPairRaw();
            if(current==null||current.optBoolean("cleared",false)||!PeerTrust.mayUpdate(SyncEngine.bindingId(current),current.optLong("transportRevision",0),
                expectedBinding,expectedRevision,current.optString("peerId"),peerId))return null;
            JSONObject next=new JSONObject(current.toString());
            if(!next.has("legacyEndpoint"))next.put("legacyEndpoint",current.getString("endpoint"));
            if(!next.has("legacyPin"))next.put("legacyPin",current.getString("pin"));
            next.put("legacyJobsAllowed",!current.has("transportRevision")||current.optBoolean("legacyJobsAllowed",false));
            next.put("stableBinding",expectedBinding).put("endpoint",endpoint).put("pin",leafPin).put("peerId",peerId)
                .put("transportRevision",Math.addExact(expectedRevision,1));
            savePairRaw(next);return next;
        }
    }
    private void savePairRaw(JSONObject pair)throws Exception{
        Cipher cipher=Cipher.getInstance("AES/GCM/NoPadding");cipher.init(Cipher.ENCRYPT_MODE,key());
        byte[] encrypted=cipher.doFinal(pair.toString().getBytes(StandardCharsets.UTF_8)),iv=cipher.getIV();
        write("pair.bin",ByteBuffer.allocate(1+iv.length+encrypted.length).put((byte)iv.length).put(iv).put(encrypted).array());
    }
    private JSONObject loadPairRaw()throws Exception{
        byte[] data=read("pair.bin");if(data==null)return null;
        ByteBuffer b=ByteBuffer.wrap(data);int size=b.get()&255;
        if(size!=12||b.remaining()<size+16)throw new IllegalStateException("配对文件无效");
        byte[] iv=new byte[size];b.get(iv);byte[] encrypted=new byte[b.remaining()];b.get(encrypted);
        Cipher cipher=Cipher.getInstance("AES/GCM/NoPadding");cipher.init(Cipher.DECRYPT_MODE,key(),new GCMParameterSpec(128,iv));
        return new JSONObject(new String(cipher.doFinal(encrypted),StandardCharsets.UTF_8));
    }
    byte[] read(String name) throws Exception {
        AtomicFile file=new AtomicFile(new File(context.getFilesDir(),name));
        if (!file.getBaseFile().exists() && !new File(file.getBaseFile().getPath()+".bak").exists()) return null;
        if (file.getBaseFile().length()>4*1024*1024) throw new IllegalStateException("本地文件超出限制");
        return file.readFully();
    }
    void write(String name, byte[] bytes) throws Exception {
        AtomicFile file=new AtomicFile(new File(context.getFilesDir(),name)); FileOutputStream out=null;
        try { out=file.startWrite(); out.write(bytes); file.finishWrite(out); }
        catch (Exception e) { if (out!=null) file.failWrite(out); throw e; }
    }
}
