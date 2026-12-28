"""Compile the real receive service against an owned in-memory Android facade.
No Android process, socket, APK, signing tool, or product runtime is used.
"""
import argparse, hashlib, json, subprocess
from pathlib import Path
p=argparse.ArgumentParser()
p.add_argument('--output',required=True)
p.add_argument('--java-home',required=True)
a=p.parse_args()
root=Path(__file__).resolve().parents[4]
out=Path(a.output).resolve()
build=(root/'artifacts'/'interconnect').resolve()
if not out.is_relative_to(build): raise SystemExit('Use artifacts/interconnect')
stubs=out/'stubs'; classes=out/'classes'
stubs.mkdir(parents=True,exist_ok=True); classes.mkdir(exist_ok=True)
files=json.loads(Path(__file__).with_name('facade.json').read_text(encoding='utf-8'))
for name,source in files.items():
 file=stubs/name;file.parent.mkdir(parents=True,exist_ok=True);file.write_text(source,encoding='utf-8')
source=root/'integrations/interconnect-topdrop/phone/android'
inputs=[source/'ReceiveLifecycle.java',source/'TopReceiveService.java',source/'ReceiveRestoreReceiver.java',Path(__file__).with_name('ReceiveLifecycleChecks.java'),*stubs.rglob('*.java')]
java=Path(a.java_home)/'bin'
commands=[
 [str(java/'javac.exe'),'--release','17','-encoding','UTF-8','-proc:none','-d',str(classes),*[str(f) for f in inputs]],
 [str(java/'java.exe'),'-Dfixture.root='+str(out/'owned-data'),'-cp',str(classes),'lab.magiccalendar.ReceiveLifecycleChecks']]
results=[]
for index,command in enumerate(commands):
 result=subprocess.run(command,capture_output=True,text=True,encoding='utf-8',errors='replace',timeout=35)
 log=result.stdout+result.stderr;(out/('compile.log' if index==0 else 'checks.log')).write_text(log,encoding='utf-8');print(log,end='')
 results.append({'step':'compile-components' if index==0 else 'service-and-policy-checks','exitCode':result.returncode})
 if result.returncode:raise SystemExit(result.returncode)
(out/'receipt.json').write_text(json.dumps({'allPass':True,'commands':results,'productionSources':[str(source/'ReceiveLifecycle.java'),str(source/'TopReceiveService.java'),str(source/'ReceiveRestoreReceiver.java')],'realAndroidAccessed':False,'networkSocketsOpened':False,'apkBuilt':False,'sourceSha256':{str(f.relative_to(root)):hashlib.sha256(f.read_bytes()).hexdigest() for f in inputs if f.is_relative_to(root)}},indent=2),encoding='utf-8')
