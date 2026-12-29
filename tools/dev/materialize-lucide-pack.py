"""Materialize the COMPLETE vector variant set; pair with --export-lucide-pack.

Generated PNG/SVG/DPI files are review/build artifacts, not runtime dependencies.
Runtime consumes embedded source SVGs so this adds no per-DPI IO or PNG caches.
"""
import argparse,hashlib,json,pathlib,re,shutil
p=argparse.ArgumentParser();p.add_argument('output',type=pathlib.Path);a=p.parse_args()
source=pathlib.Path(__file__).resolve().parents[2]/'assets/lucide-v3'
manifest=json.loads((source/'manifest.json').read_text(encoding='utf-8'))
for relative in ['LICENSE_LUCIDE.txt','manifest.json','README.md']:
    a.output.mkdir(parents=True,exist_ok=True);shutil.copyfile(source/relative,a.output/relative)
shutil.copytree(source/'mapping',a.output/'mapping',dirs_exist_ok=True)
for name,expected in manifest['icons'].items():
    svg=(source/'source-svg'/f'{name}.svg').read_bytes()
    if hashlib.sha256(svg).hexdigest()!=expected:raise ValueError(f'Source hash differs: {name}')
    dest=a.output/'source-svg'/f'{name}.svg';dest.parent.mkdir(parents=True,exist_ok=True);dest.write_bytes(svg)
    for stroke in ['1.50','1.75','2.00']:
        text=re.sub(r'stroke-width="[^"]+"',f'stroke-width="{stroke}"',svg.decode())
        for size in [16,20,24,32,48,64,96,128]:
            body=re.sub(r'\b(width|height)="24"',lambda m:f'{m[1]}="{size}"',text,count=2)
            dest=a.output/'variants'/f'stroke_{stroke.replace(".","p")}'/f'size_{size}px'/'SVG'/f'{name}.svg'
            dest.parent.mkdir(parents=True,exist_ok=True);dest.write_text(body,encoding='utf-8')
print(json.dumps({'sourceCount':len(manifest['icons']),'variantSvgCount':len(manifest['icons'])*24,'output':str(a.output)}))
