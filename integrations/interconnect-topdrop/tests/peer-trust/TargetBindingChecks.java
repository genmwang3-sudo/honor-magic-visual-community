package lab.magiccalendar;
public final class TargetBindingChecks {
    static int count;
    static void check(String message,boolean result){if(!result)throw new AssertionError(message);count++;}
    static TargetMethods.JSONObject pair(String endpoint,String pin,String token){return new TargetMethods.JSONObject().put("endpoint",endpoint).put("pin",pin).put("token",token);}
    public static void main(String[] args)throws Exception{
        String oldEndpoint="https://192.168.1.8:18451",nextEndpoint="https://192.168.1.9:18453",oldPin="a".repeat(64),nextPin="b".repeat(64),token="c".repeat(64);
        var store=new TargetMethods();store.seedRaw(pair(oldEndpoint,oldPin,token));var before=store.loadPair();String stable=TargetMethods.bindingId(before);
        check("legacy binding deterministic",stable.matches("[0-9a-f]{64}")&&stable.equals(TargetMethods.bindingId(pair(oldEndpoint,oldPin,token))));
        var legacy=new TargetMethods.JSONObject().put("endpoint",oldEndpoint).put("pin",oldPin);
        var modern=new TargetMethods.JSONObject().put("targetBinding",stable).put("endpoint",oldEndpoint).put("pin",oldPin);
        check("legacy task same original pair",TargetMethods.sameTarget(legacy,before));
        check("modern task same original pair",TargetMethods.sameTarget(modern,before));
        var migrated=pair(nextEndpoint,nextPin,token).put("stableBinding",stable).put("legacyEndpoint",oldEndpoint).put("legacyPin",oldPin).put("legacyJobsAllowed",true);
        check("migration retains actual binding",stable.equals(TargetMethods.bindingId(migrated)));
        check("legacy task survives trusted endpoint and pin migration",TargetMethods.sameTarget(legacy,migrated));
        check("modern task survives trusted endpoint and pin migration",TargetMethods.sameTarget(modern,migrated));
        var foreign=pair(oldEndpoint,oldPin,"d".repeat(64));
        check("same name other token is another pair",!TargetMethods.sameTarget(legacy,foreign)&&!TargetMethods.sameTarget(modern,foreign));
        var foreignKey=pair(oldEndpoint,nextPin,token);
        check("same address different untrusted pin rejected",!TargetMethods.sameTarget(legacy,foreignKey)&&!TargetMethods.sameTarget(modern,foreignKey));
        var wrongJob=new TargetMethods.JSONObject().put("targetBinding","e".repeat(64)).put("endpoint",oldEndpoint).put("pin",oldPin);
        check("explicit mismatching job binding rejected",!TargetMethods.sameTarget(wrongJob,migrated));
        var staleLegacy=new TargetMethods.JSONObject().put("endpoint",nextEndpoint).put("pin",oldPin);
        check("different legacy endpoint rejected",!TargetMethods.sameTarget(staleLegacy,migrated));
        check("empty pair never trusts only stable string",TargetMethods.bindingId(pair(nextEndpoint,nextPin,"").put("stableBinding",stable)).isEmpty());
        check("null pair unbound",TargetMethods.bindingId(null).isEmpty());
        check("invalid stable string falls back to original identity",TargetMethods.bindingId(pair(oldEndpoint,oldPin,token).put("stableBinding","bad")).equals(stable));
        check("load original v22 decorates stable binding",before.optBoolean("legacyJobsAllowed",false)&&before.optString("stableBinding").equals(stable));
        check("load v22 does not write decoration",!store.rawFixture().has("stableBinding")&&!store.rawFixture().has("transportRevision"));
        var trusted=store.compareAndSetTransport(stable,0,nextEndpoint,"f".repeat(64),nextPin);
        check("actual CAS saves stable legacy qualification",trusted!=null&&trusted.optBoolean("legacyJobsAllowed",false)&&TargetMethods.bindingId(trusted).equals(stable));
        check("actual CAS allows old job after trusted migration",TargetMethods.sameTarget(legacy,trusted)&&TargetMethods.sameTarget(modern,trusted));
        check("actual stale CAS rejected",store.compareAndSetTransport(stable,0,oldEndpoint,"f".repeat(64),oldPin)==null);
        var replacement=pair(oldEndpoint,oldPin,"d".repeat(64)).put("stableBinding",stable).put("legacyJobsAllowed",true);
        store.savePair(replacement);var replaced=store.loadPair();
        check("savePair never inherits legacy qualification",!replaced.optBoolean("legacyJobsAllowed",true));
        check("savePair token change computes new binding",!TargetMethods.bindingId(replaced).equals(stable));
        check("new pair cannot claim old untagged or tagged task",!TargetMethods.sameTarget(legacy,replaced)&&!TargetMethods.sameTarget(modern,replaced));
        long revision=replaced.optLong("transportRevision",0);
        var second=store.compareAndSetTransport(TargetMethods.bindingId(replaced),revision,nextEndpoint,"a".repeat(64),nextPin);
        check("later migration cannot grant legacy qualification",second!=null&&!second.optBoolean("legacyJobsAllowed",true));
        store.clearPair();check("clearPair stores nonrevivable tombstone",store.loadPair()==null&&store.rawFixture().optBoolean("cleared",false)&&!store.rawFixture().optBoolean("legacyJobsAllowed",true));
        check("clearPair stops old callback CAS",store.compareAndSetTransport(TargetMethods.bindingId(second),second.optLong("transportRevision",0),oldEndpoint,"a".repeat(64),oldPin)==null);
        store.savePair(pair(oldEndpoint,oldPin,token));check("re-pair revision does not reset",store.loadPair().optLong("transportRevision",0)>second.optLong("transportRevision",0));

        System.out.println("{\"allPass\":true,\"count\":"+count+",\"actualExtractedMethods\":true,\"apkBuilt\":false}");
    }
}