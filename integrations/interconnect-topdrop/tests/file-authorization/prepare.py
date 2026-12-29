"""Extract production guards verbatim; replace Android/Keystore/network boundaries only."""
import argparse, hashlib, json
import xml.etree.ElementTree as ET
from pathlib import Path

p=argparse.ArgumentParser();p.add_argument("--repo",required=True);p.add_argument("--output",required=True);a=p.parse_args()
repo=Path(a.repo);out=Path(a.output);phone=repo/"integrations/interconnect-topdrop/phone/android";tests=Path(__file__).parent
generated=out/"generated";generated.mkdir(parents=True,exist_ok=True)
extractions=[]
def between(text,start,end,file):
    lo=text.find(start);hi=text.find(end,lo+len(start))
    if lo<0 or hi<0 or text.find(start,lo+len(start))>=0:raise RuntimeError(f"Production extraction boundary changed: {file}: {start}")
    part=text[lo:hi];extractions.append({"source":file,"start":start,"end":end,"sha256":hashlib.sha256(part.encode()).hexdigest()});return part
sync=(phone/"SyncEngine.java").read_text(encoding="utf-8")
store=(phone/"PrivateStore.java").read_text(encoding="utf-8")
pinned=(phone/"PinnedClient.java").read_text(encoding="utf-8")
ns="{http://schemas.android.com/apk/res/android}"
manifest=ET.parse(phone/"AndroidManifest.xml").getroot()
launcher=manifest.find("./application/activity[@"+ns+"name='.HomeActivity']")
meta=launcher.find("meta-data[@"+ns+"name='android.app.shortcuts']")
targets=ET.parse(phone/"res"/(meta.attrib[ns+"resource"][1:]+".xml")).getroot().findall("share-target")
if len(targets)!=1 or targets[0].get(ns+"targetClass")!=manifest.get("package")+".HomeActivity":
    raise ValueError("Sharing shortcut must resolve to the original single-task activity")
media={"image/*","video/*","audio/*","application/*"}
if {d.get(ns+"mimeType") for d in targets[0].findall("data")}!=media:
    raise ValueError("Wrong Direct Share file types")
for verb in ("SEND","SEND_MULTIPLE"):
    filters=launcher.findall("intent-filter/action[@"+ns+"name='android.intent.action."+verb+"']/..")
    if len(filters)!=1 or not media.union({"*/*"})<={d.get(ns+"mimeType") for d in filters[0].findall("data")}:
        raise ValueError("Expected a single ordinary share entry with wildcard fallback for "+verb)
panel=(phone/"FilePanel.java").read_text(encoding="utf-8")
parts={
"SHARE_CATEGORY":targets[0].find("category").attrib[ns+"name"],
"SHARE_RECEIVE":between(panel,"    void receiveShare(","    void shareFailed(","FilePanel.java"),
"SHARE_GUARDS":between(panel,"    private void clearSharedSelection()","    private String autoBinding()","FilePanel.java"),
"SHARE_AUTO":between(panel,"    private void tryAutomaticShare()","    private void updateShareControls(","FilePanel.java"),
"SHARE_SEND":between(panel,"    private void startSharedSend(","    @Override public void onRequestPermissionsResult(","FilePanel.java"),
"SYNC_STATE":between(sync,"    public interface Listener","    private final Context context;","SyncEngine.java"),
"SYNC_TARGET":between(sync,"    static String bindingId(JSONObject pair)","    private void publish()","SyncEngine.java"),
"SYNC_PUBLISH":between(sync,"    private void publish()","    static String friendly(","SyncEngine.java"),
"SYNC_FORGET":between(sync,"    public void forgetPair()","    public void sync(","SyncEngine.java"),
"SYNC_PERFORM":between(sync,"    interface Operation {","    public void listCalendars()","SyncEngine.java"),
"STORE_PAIR":between(store,"    void savePair(JSONObject pair)","    private void savePairRaw(","PrivateStore.java"),
"PINNED_FAILURE":between(pinned,"    public static final class HttpFailure","    public static String hex(","PinnedClient.java"),
"PINNED_HEX":between(pinned,"    public static String hex(","    public static void validateEndpoint(","PinnedClient.java"),
"PINNED_READ":between(pinned,"    static byte[] readLimited(","    public static JSONObject post(","PinnedClient.java"),
"PINNED_EXCHANGE":between(pinned,"    static RawResponse exchange(HttpsURLConnection","    }\n}","PinnedClient.java")+"    }\n",
}
# Keep the production file transfer and sharing entry points intact.
sources=("FileEngine.java","FileStreamClient.java","PeerTrust.java","TransferHistory.java","SharedFiles.java","ComputerShareTarget.java")
for name in sources:
    (generated/name).write_bytes((phone/name).read_bytes())
for name in ("SyncEngine","PrivateStore","PinnedClient","ShareTargetChecks","ShortcutInfo","ShortcutManager"):
    body=(tests/(name+".fixture.java")).read_text(encoding="utf-8")
    for key,value in parts.items():body=body.replace("@@"+key+"@@",value)
    if "@@" in body:raise RuntimeError(f"Unfilled fixture placeholder: {name}")
    (generated/(name+".java")).write_text(body,encoding="utf-8")
for name,body in json.loads((tests/"facade.json").read_text(encoding="utf-8")).items():
    target=generated/name;target.parent.mkdir(parents=True,exist_ok=True);target.write_text(body,encoding="utf-8")
(out/"extractions.json").write_text(json.dumps(extractions,indent=2),encoding="utf-8")
print(f"Prepared {len(extractions)} verbatim production sections plus {len(sources)} complete production classes.")
