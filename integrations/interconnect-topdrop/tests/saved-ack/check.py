"""Compile and run actual TopReceiveService.receive against explicit owned platform boundaries."""
import argparse,hashlib,json,subprocess
from pathlib import Path
p=argparse.ArgumentParser();p.add_argument("--output",required=True);p.add_argument("--java-home",required=True);p.add_argument("--control-source")
a=p.parse_args();root=Path(__file__).resolve().parents[4];tests=Path(__file__).parent;out=Path(a.output).resolve()
allowed=(root/'artifacts'/'interconnect').resolve()
if not out.is_relative_to(allowed):raise SystemExit("Use this line owned build artifacts")
if out.exists():raise SystemExit("Use a new output directory")
stubs=out/"stubs";classes=out/"classes";stubs.mkdir(parents=True);classes.mkdir()
base=json.loads((tests.parent/"phone-receive-lifecycle/facade.json").read_text(encoding="utf-8"))
base.update(json.loads((tests/"facade-overrides.json").read_text(encoding="utf-8")))
for name,source in base.items():
 target=stubs/name;target.parent.mkdir(parents=True,exist_ok=True);target.write_text(source,encoding="utf-8")
phone=root/"integrations/interconnect-topdrop/phone/android"
service=Path(a.control_source) if a.control_source else phone/"TopReceiveService.java"
inputs=[phone/"ReceiveLifecycle.java",service,phone/"ReceiveRestoreReceiver.java",tests/"SavedAckChecks.java",*stubs.rglob("*.java")]
java=Path(a.java_home)/"bin"
commands=[
 [str(java/"javac.exe"),"--release","17","-encoding","UTF-8","-proc:none","-d",str(classes),*[str(f) for f in inputs]],
 [str(java/"java.exe"),"-Dfixture.root="+str(out/"owned-data"),"-cp",str(classes),"lab.magiccalendar.SavedAckChecks",*(["--observe-lost"] if a.control_source else [])]]
for i,command in enumerate(commands):
 result=subprocess.run(command,capture_output=True,text=True,encoding="utf-8",errors="replace",timeout=35)
 log=result.stdout+result.stderr;(out/("compile.log" if i==0 else "checks.json")).write_text(log,encoding="utf-8")
 if result.returncode:print(log);raise SystemExit(result.returncode)
checks=json.loads((out/"checks.json").read_text(encoding="utf-8"))
receipt={"control":bool(a.control_source),"checks":checks,"actualReceive":True,"realAndroidAccessed":False,"networkSocketsOpened":False,"apkBuilt":False,
 "productionSources":[{"path":str(f),"sha256":hashlib.sha256(f.read_bytes()).hexdigest()} for f in inputs[:3]],
 "testSources":[{"path":str(f),"sha256":hashlib.sha256(f.read_bytes()).hexdigest()} for f in [Path(__file__),tests/"SavedAckChecks.java",tests/"facade-overrides.json",tests.parent/"phone-receive-lifecycle/facade.json"]]}
(out/"receipt.json").write_text(json.dumps(receipt,indent=2),encoding="utf-8")
print(json.dumps(checks,ensure_ascii=False))
