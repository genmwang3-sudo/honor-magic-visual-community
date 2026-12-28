"""Exercise the production Android clipboard adapter with an in-memory Activity, clipboard and transport."""
import argparse
import json
from pathlib import Path
import subprocess

p = argparse.ArgumentParser()
p.add_argument("--output", required=True)
p.add_argument("--java-home", required=True)
args = p.parse_args()
here = Path(__file__).resolve().parent
out = Path(args.output).resolve()
if out.exists():
    raise SystemExit("Choose a fresh fixture directory")
stubs = out / "stubs"
classes = out / "classes"
classes.mkdir(parents=True)
facade = json.loads((here / "phone-facade.json").read_text(encoding="utf-8"))
# Reuse the receive service's isolated JSON facade for the mock HTTP body.
common = json.loads((here.parent / "phone-receive-lifecycle/facade.json").read_text(encoding="utf-8"))
for name in ("org/json/JSONObject.java", "org/json/JSONArray.java"):
    facade[name] = common[name]
facade["org/json/JSONObject.java"] = facade["org/json/JSONObject.java"].replace(
    "public boolean optBoolean(String k,boolean d)", "public boolean optBoolean(String k){return optBoolean(k,false);} public boolean optBoolean(String k,boolean d)")
for name, source in facade.items():
    file = stubs / name
    file.parent.mkdir(parents=True, exist_ok=True)
    file.write_text(source, encoding="utf-8")
phone = here.parents[1] / "phone/android"
inputs = [phone / name for name in ("ClipboardLease.java", "PairedClipAccess.java", "PhoneClipboard.java")]
java = Path(args.java_home) / "bin"
commands = [
    ("compile.log", [java/"javac.exe", "--release", "17", "-proc:none", "-encoding", "UTF-8", "-d", classes,
                     *inputs, here/"ClipboardChecks.java", *stubs.rglob("*.java")]),
    ("checks.json", [java/"java.exe", "-cp", classes, "lab.magiccalendar.ClipboardChecks"]),
]
for name, command in commands:
    run = subprocess.run(command, capture_output=True, timeout=45)
    (out/name).write_bytes(run.stdout + run.stderr)
    print((run.stdout + run.stderr).decode("utf-8", errors="replace"), end="")
    if run.returncode:
        raise SystemExit(run.returncode)
