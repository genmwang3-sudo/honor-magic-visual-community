param([string]$OutputDirectory,[string]$Python='python')
$ErrorActionPreference='Stop'
$root=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
if(-not $OutputDirectory){$OutputDirectory=Join-Path $root 'artifacts/bilibili-card-service'}
$output=[IO.Path]::GetFullPath($OutputDirectory)
. (Join-Path $PSScriptRoot 'owned-build-path.ps1')
if(!(Test-MagicOwnedBuildPath -SourceRoot $root -Path $output) -or (Test-Path -LiteralPath $output)){throw 'Use a fresh, owned build directory.'}
[void][IO.Directory]::CreateDirectory($output)
$source=Join-Path $root 'integrations/bilibili-dynamic'
& $Python -c "import importlib.metadata as m,pathlib,sys; rows=[s.strip().split('==') for s in pathlib.Path(sys.argv[1]).read_text().splitlines() if s.strip()]; bad=[n+' expected '+v+' got '+m.version(n) for n,v in rows if m.version(n)!=v]; print('\n'.join(bad)); sys.exit(bool(bad))" (Join-Path $source 'requirements.lock')
if($LASTEXITCODE -ne 0){throw 'Use an isolated Python environment with requirements.lock. This script never installs dependencies.'}
$sourceFiles=@(Get-ChildItem -LiteralPath $source -Recurse -File | Where-Object {$_.Extension -in @('.py','.json','.lock','.html')} | ForEach-Object {@{path=$_.FullName.Substring($source.Length+1);sha256=(Get-FileHash -LiteralPath $_.FullName).Hash}})
& $Python -c "import importlib.metadata as m,pathlib,sys;rows=[s.strip().split('==') for s in pathlib.Path(sys.argv[1]).read_text().splitlines() if s.strip()];bad=[n for n,v in rows if m.version(n)!=v];sys.exit(bool(bad))" (Join-Path $source 'build-requirements.lock')
if($LASTEXITCODE -ne 0){throw 'Build tools differ from build-requirements.lock.'}
& $Python -m PyInstaller --noconfirm --onedir --console --noupx --name BiliDynamicCardService --distpath $output --workpath (Join-Path $output 'work') --specpath (Join-Path $output 'spec') --paths $source --add-data ((Join-Path $source 'web')+';web') --add-data ((Join-Path $source 'schemas')+';schemas') --collect-submodules uvicorn --exclude-module PIL --exclude-module qrcode.image.pil --hidden-import anyio._backends._asyncio --exclude-module matplotlib --exclude-module numpy --exclude-module pandas --exclude-module torch (Join-Path $source 'desktop_entry.py') *> (Join-Path $output 'build.log')
if($LASTEXITCODE -ne 0){Get-Content -LiteralPath (Join-Path $output 'build.log') -Tail 25;throw 'Bilibili companion build failed.'}
$bundle=Join-Path $output 'BiliDynamicCardService'
# Copy dependency notices from their installed metadata, without site credentials or config.
& $Python -c "import importlib.metadata as m,pathlib,sys,shutil; out=pathlib.Path(sys.argv[2])/'third-party-licenses'; out.mkdir(); names=[x.split('==')[0] for x in pathlib.Path(sys.argv[1]).read_text().splitlines() if x.strip()]+['pyinstaller']; [(shutil.copyfile(d.locate_file(f),out/(n+'-'+pathlib.Path(str(f)).name))) for n in names for d in [m.distribution(n)] for f in d.files or [] if ('license' in str(f).lower() or 'copying' in str(f).lower()) and pathlib.Path(d.locate_file(f)).is_file()]; p=pathlib.Path(sys.base_prefix)/'LICENSE.txt'; shutil.copyfile(p,out/'Python-LICENSE.txt') if p.is_file() else None" (Join-Path $source 'requirements.lock') $bundle
if($LASTEXITCODE -ne 0){throw 'Dependency notices could not be collected.'}
foreach($file in $sourceFiles){if($file.sha256 -cne (Get-FileHash -LiteralPath (Join-Path $source $file.path)).Hash){throw 'Service source changed during build. Use a fresh output directory.'}}
$files=@(Get-ChildItem -LiteralPath $bundle -Recurse -File | ForEach-Object {@{path=$_.FullName.Substring($bundle.Length+1);sha256=(Get-FileHash -LiteralPath $_.FullName).Hash}})
@{schemaVersion=1;protocol='Magic.BilibiliDynamic.Card/1';sourceFiles=$sourceFiles;files=$files;ownedLifecycle='parent-stdin';testAccountIncluded=$false}|ConvertTo-Json -Depth 5|Set-Content -LiteralPath (Join-Path $bundle 'service-build.json') -Encoding utf8
Write-Output $bundle
