"""Import a reviewed local set plus a pinned official batch; never execute packages."""
import argparse, base64, hashlib, json, pathlib, re, shutil, tarfile

p=argparse.ArgumentParser()
p.add_argument('source',type=pathlib.Path)
p.add_argument('upstream',type=pathlib.Path)
p.add_argument('--root',type=pathlib.Path,default=pathlib.Path(__file__).resolve().parents[2])
a=p.parse_args()
out=a.root/'assets'/'lucide-v3'
expected='QhdZ60O7Zcs/e8gw40uMfEn055xZTHBZoNi0xb+/1R2dTd0v4FXS46VL6rKSwC+V92tLBiqsAbCcijy7Wy4j4w=='
if base64.b64encode(hashlib.sha512(a.upstream.read_bytes()).digest()).decode()!=expected: raise ValueError('Official pinned package integrity differs')
(out/'source-svg').mkdir(parents=True,exist_ok=True)
(out/'mapping').mkdir(exist_ok=True)
sources=sorted((a.source/'source-svg').glob('*.svg'))
if len(sources)!=111: raise ValueError('Expected the complete reviewed v3 set (111 SVGs)')
for src in sources: shutil.copyfile(src,out/'source-svg'/src.name)
for src in (a.source/'mapping').iterdir():
    if src.suffix in ['.json','.csv']: shutil.copyfile(src,out/'mapping'/src.name)
shutil.copyfile(a.source/'LICENSE_LUCIDE.txt',out/'LICENSE_LUCIDE.txt')
supplement='play pause skip-back skip-forward chevron-down sun cloud cloud-rain cloud-snow cloud-lightning cloud-fog wind circle check-check square arrow-up-right arrow-down-right download upload share-2 eye eye-off unlink circle-check circle-x heart link-2 zoom-in zoom-out menu triangle-alert help-circle headphones monitor-up circle-pause circle-play flame circle-off'.split()
extra_aliases={}
for filename in ('context-menu-aliases.json','toolbar-menu-aliases.json','folder-menu-aliases.json','start-view-aliases.json','module-menu-aliases.json'):
    mapping=out/'mapping'/filename
    if mapping.exists(): extra_aliases.update(json.loads(mapping.read_text(encoding='utf-8')))
supplement=sorted(set(supplement)|set(extra_aliases.values()))
with tarfile.open(a.upstream,'r:gz') as archive:
    members={m.name:m for m in archive.getmembers() if m.isfile()}
    for name in supplement:
        dest=out/'source-svg'/f'{name}.svg'
        if dest.exists(): continue
        member=members.get(f'package/icons/{name}.svg')
        if member is None: raise ValueError(f'Missing official batch member {name}')
        data=archive.extractfile(member).read()
        if len(data)>16384 or b'<svg' not in data or b'<script' in data: raise ValueError('Invalid SVG')
        dest.write_bytes(data)

aliases={'add':'plus','close':'x','delete':'trash','edit':'pencil-line','rename':'pencil-line','left':'chevron-left','right':'chevron-right','up':'chevron-up','down':'chevron-down','previous':'skip-back','next':'skip-forward','refresh':'refresh-cw','restart':'rotate-cw','reset':'rotate-ccw','reload':'refresh-cw','location':'map-pin','temperature':'thermometer','thermometer':'thermometer','usage':'gauge','status':'square-activity','storage':'hard-drive','gpu':'circuit-board','memory':'memory-stick','image':'image','file':'file','more':'ellipsis','resize':'maximize-2','copyaspath':'copy','paste':'clipboard-paste','cut':'scissors','sharing':'share-2','modernsharing':'share-2','share':'share-2','open':'folder-open','shutdown':'power','exit':'log-out','sleep':'moon','night':'moon','dark':'moon','brightness':'sun','notifications':'bell','notification':'bell','notification-settings':'bell','account':'circle-user-round','user':'circle-user-round','calendar':'calendar-days','keyboard':'keyboard','tray':'chevron-up','quick-settings':'sliders-horizontal','quick':'sliders-horizontal','settings':'settings','headphone':'headphones','headset':'headset','phone':'smartphone','tablet':'tablet','pc':'monitor','audio':'volume-2','volume':'volume-2','mute':'volume-x','muted':'volume-x','microphone':'mic','network':'wifi','wireless':'wifi','ethernet':'cable','font':'type','font-size':'type','weight':'bold','undo':'undo-2','unpin':'pin','info':'info','check':'check','checkmark':'check','app':'app-window','window':'app-window','minimize':'minimize-2','maximize':'maximize-2','remove':'square-minus','enlarge':'maximize-2','collapse':'minimize-2','restore':'rotate-ccw','view':'eye','search':'search','music':'eighth-note','media':'eighth-note','cleanup':'hard-drive','clock':'clock-3','pasteimage':'clipboard-paste','paste-image':'clipboard-paste','day':'sun','sunny':'sun'}
svg_files=sorted((out/'source-svg').glob('*.svg'))
aliases.update({'Speaker': 'volume-2', 'SpeakerMute': 'volume-x', 'Microphone': 'mic', 'WiFi4': 'wifi', 'Bluetooth': 'bluetooth', 'TbBluetooth': 'bluetooth', 'BsMouse': 'mouse', 'BsKeyboard': 'keyboard', 'IoHeadset': 'headphones', 'IoPhonePortraitOutline': 'smartphone', 'FaComputer': 'laptop', 'grid': 'layout-grid', 'list': 'list-ordered', 'checkmark2': 'check'})
aliases.update({'track-previous': 'skip-back', 'track-next': 'skip-forward', 'havenotify': 'bell'})
aliases['apps']='layout-grid'
aliases['locate']='locate-fixed'
for row in json.loads((out/'mapping/icon-map.json').read_text(encoding='utf-8-sig')):
    if row.get('key') and row.get('icon') and (out/'source-svg'/(row['icon']+'.svg')).exists(): aliases.setdefault(row['key'],row['icon'])
for key,value in extra_aliases.items():
    if not (out/'source-svg'/(value+'.svg')).exists(): raise ValueError(f'Missing reviewed icon {value}')
    aliases[key]=value
hashes={f.stem:hashlib.sha256(f.read_bytes()).hexdigest() for f in svg_files}
manifest={'schemaVersion':1,'sourceSet':'MagicVision_Lucide_v3_ALL','reviewedCount':111,'count':len(svg_files),'strokeWidth':1.75,'viewBox':[0,0,24,24],'upstreamBatch':{'package':'lucide-static','version':'1.72.0','sha256':hashlib.sha256(a.upstream.read_bytes()).hexdigest()},'icons':hashes,'aliases':aliases,'formats':{'native':'Direct2D SVG vectors at actual DPI','strokeWidths':[1.5,1.75,2.0],'sizes':[16,20,24,32,48,64,96,128],'dpiLogicalSizes':[16,20,24],'dpiScales':[1,1.25,1.5,1.75,2,2.25,2.5,3]}}
(out/'manifest.json').write_text(json.dumps(manifest,ensure_ascii=False,indent=2)+'\n',encoding='utf-8')
lines=['#pragma once','// Generated from assets/lucide-v3. Rebuild with tools/dev/import-lucide-assets.py.','namespace NativeLucideAssets {','inline const std::map<std::wstring,std::string_view> Svg{']
for f in svg_files:
    svg=f.read_text(encoding='utf-8').strip()
    lines.append('{L"'+f.stem+'",R"LUCIDE('+svg+')LUCIDE"},')
lines+=['};','inline const std::map<std::wstring,std::wstring> Aliases{']
for k,v in sorted(aliases.items()): lines.append('{L"'+k+'",L"'+v+'"},')
lines+=['};','}']
(a.root/'src/composition-trial/native-lucide-assets.h').write_text('\n'.join(lines)+'\n',encoding='utf-8')
print(json.dumps({'count':len(svg_files),'reviewed':111,'supplement':len(svg_files)-111,'root':str(out)}))
