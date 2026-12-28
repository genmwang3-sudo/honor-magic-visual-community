"""Prepare/apply one reversible Seelen flag while its GUI is stopped. No Windows wallpaper writes."""
import argparse,datetime,hashlib,importlib.util,json,os,pathlib,uuid
ROOT=pathlib.Path(__file__).resolve().parents[2]
TARGET=pathlib.Path(os.environ['APPDATA'])/'com.seelen.seelen-ui/settings.json'
KEY='@seelen/wallpaper-manager'
p=argparse.ArgumentParser();p.add_argument('mode',choices=['prepare','apply','restore']);p.add_argument('--prepared');a=p.parse_args()
sha=lambda b:hashlib.sha256(b).hexdigest()
if a.mode=='prepare':
 before=TARGET.read_bytes();old=json.loads(before.decode('utf-8-sig'));new=json.loads(before.decode('utf-8-sig'))
 if old['byWidget'][KEY]['enabled'] is not True:raise ValueError('Expected the currently enabled extra wallpaper layer')
 new['byWidget'][KEY]['enabled']=False
 stamp=datetime.datetime.now(datetime.timezone(datetime.timedelta(hours=8)))
 directory=ROOT/'evidence/wallpaper/2026-10-16'/uuid.uuid4().hex;directory.mkdir(parents=True)
 candidate=(json.dumps(new,ensure_ascii=False,indent=2)+'\n').encode('utf-8')
 (directory/'before.json').write_bytes(before);(directory/'candidate.json').write_bytes(candidate)
 manifest={'at':stamp.isoformat(),'owner':str(ROOT),'target':str(TARGET),'package':'Seelen.SeelenUI_2.8.9.0_x64__p6yyn03m1894e','beforeSha256':sha(before),'candidateSha256':sha(candidate),'setting':KEY,'beforeEnabled':True,'candidateEnabled':False,'scope':'Disable only Seelen wallpaper view; keep Windows native renderer and its existing settings.'}
 (directory/'manifest.json').write_text(json.dumps(manifest,ensure_ascii=False,indent=2),encoding='utf-8')
 print(json.dumps({'prepared':str(directory),'active':False},ensure_ascii=False))
else:
 directory=pathlib.Path(a.prepared or '').resolve()
 if not directory.is_relative_to(ROOT/'evidence/wallpaper'):raise ValueError('Unexpected preparation path')
 manifest=json.loads((directory/'manifest.json').read_text(encoding='utf-8'))
 if manifest['owner']!=str(ROOT) or pathlib.Path(manifest['target'])!=TARGET:raise ValueError('Owner/target mismatch')
 before=(directory/'before.json').read_bytes();candidate=(directory/'candidate.json').read_bytes()
 if sha(before)!=manifest['beforeSha256'] or sha(candidate)!=manifest['candidateSha256']:raise ValueError('Prepared bytes changed')
 old=json.loads(before.decode('utf-8-sig'));new=json.loads(candidate.decode('utf-8'))
 restored=json.loads(candidate.decode('utf-8'));restored['byWidget'][KEY]['enabled']=old['byWidget'][KEY]['enabled']
 if restored!=old:raise ValueError('Candidate changes more than the wallpaper flag')
 spec=importlib.util.spec_from_file_location('process_probe',ROOT/'tools/p0/measure_process_group.py');probe=importlib.util.module_from_spec(spec);spec.loader.exec_module(probe)
 if any(row['name'].lower()=='seelen-ui.exe' for row in probe.processes().values()):raise RuntimeError('Stop Seelen before replacing its saved configuration')
 current=TARGET.read_bytes();expected=old if a.mode=='apply' else new
 current_document=json.loads(current.decode('utf-8-sig'))
 def normalized(document):
  value=json.loads(json.dumps(document))
  themes=value.get('activeThemes')
  if isinstance(themes,list) and all(isinstance(theme,str) for theme in themes):value['activeThemes']=list(dict.fromkeys(themes))
  return value
 if normalized(current_document)!=normalized(expected):raise ValueError('Settings changed since preparation; preserve them and prepare again')
 # Seelen normalizes duplicate active theme IDs at startup. Preserve that current
 # representation; restore only our flag rather than reintroducing duplicates.
 current_document['byWidget'][KEY]['enabled']=a.mode=='restore'
 replacement=(json.dumps(current_document,ensure_ascii=False,indent=2)+'\n').encode('utf-8')
 pending=TARGET.with_name('settings.magic-wallpaper-'+uuid.uuid4().hex+'.tmp')
 with pending.open('xb') as file:file.write(replacement);file.flush();os.fsync(file.fileno())
 os.replace(pending,TARGET)
 if TARGET.read_bytes()!=replacement:raise ValueError('Settings replacement verification failed')
 print(json.dumps({'mode':a.mode,'written':True,'enabled':a.mode=='restore','settingsOtherThanWallpaperPreserved':True}))
