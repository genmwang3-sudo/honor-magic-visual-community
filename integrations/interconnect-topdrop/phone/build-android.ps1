param(
    [Parameter(Mandatory)][string]$OutputDirectory,
    [Parameter(Mandatory)][string]$SigningKey,
    [Parameter(Mandatory)][string]$PreviousApk
)
$ErrorActionPreference='Stop'
$phone=$PSScriptRoot
$repo=[IO.Path]::GetFullPath((Join-Path $phone '../../..'))
. (Join-Path $repo 'tools/workspace/Workspace.ps1')
$ctx=Get-MagicWorkspaceContext $repo
$build=[IO.Path]::GetFullPath($OutputDirectory)
if((Test-Path -LiteralPath $build) -or !(Test-MagicWorkspaceOutput $repo $build)){throw 'Use a fresh output in this line build area.'}
$null=Set-MagicWorkspaceEnvironment $ctx
$javaHome=Join-Path $ctx.Tools 'jdk'
$java=Join-Path $javaHome 'bin/java.exe'
$tools=Join-Path $ctx.Tools 'android-sdk/build-tools/37.0.0'
$platform=Join-Path $ctx.Tools 'android-sdk/platforms/android-36/android.jar'
$zxing=Join-Path $ctx.Tools 'vendor/zxing-core-3.5.4.jar'
$signer=Join-Path $tools 'lib/apksigner.jar'
$aapt=Join-Path $tools 'aapt2.exe'
$key=(Get-Item -LiteralPath $SigningKey -ErrorAction Stop).FullName
if(!$env:MAGIC_ANDROID_STORE_PASSWORD){throw 'Provide the existing signing store password in the private build environment.'}
$expectedSigner='d4bbea32f8037f7c318e9ed7c64e4986a27a1103f0bcbfb4745128fc2581b9d3'
$previousSha='95F0D8F8A98A0F4D818AD393668DED88D67D9373646B9218BC46B9ED4E266B46'
if((Get-FileHash -LiteralPath $PreviousApk).Hash -cne $previousSha){throw 'Expected the frozen r5/v22 APK'}
if((Get-FileHash -LiteralPath $zxing).Hash -cne '71DE5D89341B5FCF5DD89DA7F44E84D825D0E084CDF3EC77C9ABE26B0F0CEB13'){throw 'Incorrect offline ZXing dependency'}
$previousBadging=(& $aapt dump badging $PreviousApk) -join [Environment]::NewLine
if($LASTEXITCODE -or $previousBadging -notmatch "package: name='lab\.magiccalendar' versionCode='22' "){throw 'Invalid older package'}
function Confirm-Signer([string]$File){
    $lines=@(& $java -jar $signer verify --verbose --print-certs $File)
    if($LASTEXITCODE){throw 'APK signature verification failed'}
    $digests=@($lines | ForEach-Object {if($_ -match 'certificate SHA-256 digest:\s*([a-fA-F0-9]{64})\s*$'){$Matches[1].ToLowerInvariant()}} | Select-Object -Unique)
    if($digests.Count -ne 1 -or $digests[0] -cne $expectedSigner -or !($lines -match '^Verified using v2 scheme .*true$') -or !($lines -match '^Verified using v3 scheme .*true$')){throw 'Required original Android signer and v2/v3 signatures not verified'}
}
Confirm-Signer $PreviousApk
# Public certificate lookup only. Never generate, copy or export a signing key.
$entry=@(& (Join-Path $javaHome 'bin/keytool.exe') '-J-Duser.language=en' '-J-Duser.country=US' -list -v -alias lab -keystore $key -storetype PKCS12 -storepass:env MAGIC_ANDROID_STORE_PASSWORD)
if($LASTEXITCODE -or !($entry -match 'PrivateKeyEntry') -or !(($entry -replace ':','').ToLowerInvariant() -match $expectedSigner)){throw 'Signing input is not the original APK identity'}
$manifestPath=Join-Path $phone 'android/AndroidManifest.xml'
$manifest=([xml](Get-Content -LiteralPath $manifestPath -Raw)).DocumentElement
$ns='http://schemas.android.com/apk/res/android'
$code=[int]$manifest.GetAttribute('versionCode',$ns)
$name=$manifest.GetAttribute('versionName',$ns)
if($manifest.GetAttribute('package') -cne 'lab.magiccalendar' -or $code -le 22 -or $name -notmatch '^\d+\.\d+\.\d+$'){throw 'Invalid upgrade manifest'}
$work=Join-Path $build 'work'
$classes=Join-Path $work 'classes';$dex=Join-Path $work 'dex';$assets=Join-Path $work 'assets'
foreach($dir in @($classes,$dex,$assets)){[void][IO.Directory]::CreateDirectory($dir)}
$noticeNames=@('ZXING-LICENSE.txt','LUCIDE-LICENSE.txt','BACKDROP-LICENSE.txt','BACKDROP-NOTICE.txt','THIRD-PARTY-NOTICES.txt')
foreach($file in $noticeNames){Copy-Item -LiteralPath (Join-Path $phone ('deps/'+$file)) -Destination $assets}
Copy-Item -LiteralPath (Join-Path $phone 'android/liquid-glass.agsl') -Destination $assets
$files=@(Get-ChildItem -LiteralPath (Join-Path $phone 'android') -Recurse -File | Sort-Object FullName)
$inputs=[ordered]@{};foreach($file in $files){$inputs[$file.FullName.Substring($phone.Length+1).Replace('\','/')]=(Get-FileHash -LiteralPath $file.FullName).Hash}
foreach($file in $noticeNames){$inputs['deps/'+$file]=(Get-FileHash -LiteralPath (Join-Path $phone ('deps/'+$file))).Hash}
$sources=@($files|Where-Object Extension -ceq '.java'|ForEach-Object FullName)
& (Join-Path $javaHome 'bin/javac.exe') --release 17 -proc:none -encoding UTF-8 -classpath "$platform;$zxing" -d $classes @sources
if($LASTEXITCODE){throw 'javac failed'}
$classesJar=Join-Path $work 'classes.jar'
& (Join-Path $javaHome 'bin/jar.exe') --create --file $classesJar --date=2000-01-01T00:00:00Z -C $classes .
if($LASTEXITCODE){throw 'jar failed'}
& $java -cp (Join-Path $tools 'lib/d8.jar') com.android.tools.r8.D8 --release --min-api 26 --lib $platform --output $dex $classesJar $zxing
if($LASTEXITCODE){throw 'D8 failed'}
$resources=Join-Path $work 'resources.zip'
& $aapt compile --dir (Join-Path $phone 'android/res') -o $resources
if($LASTEXITCODE){throw 'Resource compilation failed'}
$unsigned=Join-Path $work 'unsigned.apk'
& $aapt link -I $platform --manifest $manifestPath -A $assets -o $unsigned $resources
if($LASTEXITCODE){throw 'Resource link failed'}
$zip=[IO.Compression.ZipFile]::Open($unsigned,[IO.Compression.ZipArchiveMode]::Update)
try{
    foreach($file in Get-ChildItem -LiteralPath $dex -Filter '*.dex' -File|Sort-Object Name){
        $item=[IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip,$file.FullName,$file.Name,[IO.Compression.CompressionLevel]::Optimal)
        $item.LastWriteTime=[DateTimeOffset]::new(2000,1,1,0,0,0,[TimeSpan]::Zero)
    }
}finally{$zip.Dispose()}
$aligned=Join-Path $work 'aligned.apk'
& (Join-Path $tools 'zipalign.exe') -p 4 $unsigned $aligned
if($LASTEXITCODE){throw 'zipalign failed'}
$signed=Join-Path $work 'verified.apk'
$keyPass=if($env:MAGIC_ANDROID_KEY_PASSWORD){'env:MAGIC_ANDROID_KEY_PASSWORD'}else{'env:MAGIC_ANDROID_STORE_PASSWORD'}
& $java -jar $signer sign --ks $key --ks-key-alias lab --ks-pass env:MAGIC_ANDROID_STORE_PASSWORD --key-pass $keyPass --v1-signing-enabled false --v2-signing-enabled true --v3-signing-enabled true --v4-signing-enabled false --out $signed $aligned
if($LASTEXITCODE){throw 'Signing with original identity failed'}
Confirm-Signer $signed
$badging=@(& $aapt dump badging $signed)
if($LASTEXITCODE -or !($badging -like "package: name='lab.magiccalendar' versionCode='$code' versionName='$name' *") -or !($badging -ceq "minSdkVersion:'26'") -or !($badging -ceq "targetSdkVersion:'37'")){throw 'Built APK does not match the upgrade contract'}
foreach($relative in $inputs.Keys){if((Get-FileHash -LiteralPath (Join-Path $phone $relative)).Hash -cne $inputs[$relative]){throw 'Android source changed during build'}}
$artifactName="hulian-$name-vc$code.apk";$apk=Join-Path $build $artifactName
[IO.File]::Move($signed,$apk)
$hash=(Get-FileHash -LiteralPath $apk).Hash
$lockedTools=[ordered]@{}
foreach($file in @($java,(Join-Path $javaHome 'bin/javac.exe'),(Join-Path $javaHome 'bin/jar.exe'),$aapt,(Join-Path $tools 'zipalign.exe'),(Join-Path $tools 'lib/d8.jar'),$signer,$platform,$zxing)){
    $lockedTools[$file.Substring($ctx.Tools.Length+1).Replace('\','/')]=(Get-FileHash -LiteralPath $file).Hash
}
$receipt=[ordered]@{format='Magic.Interconnect.AndroidBuild/1';sourceCommit=(git --no-optional-locks -C $repo rev-parse HEAD).Trim();package='lab.magiccalendar';versionName=$name;versionCode=$code;minSdk=26;targetSdk=37;apk=$artifactName;sha256=$hash;bytes=(Get-Item -LiteralPath $apk).Length;signerSha256=$expectedSigner;signatures=@('v2','v3');previousSha256=$previousSha;sourceFiles=$inputs;tools=$lockedTools}
[IO.File]::WriteAllText((Join-Path $build 'android-build.json'),($receipt|ConvertTo-Json -Depth 5),[Text.UTF8Encoding]::new($false))
[IO.File]::WriteAllText((Join-Path $build 'SHA256SUMS.txt'),"$hash  $artifactName"+[Environment]::NewLine,[Text.UTF8Encoding]::new($false))
[pscustomobject]$receipt|Select-Object package,versionName,versionCode,apk,sha256,signerSha256,bytes|ConvertTo-Json
