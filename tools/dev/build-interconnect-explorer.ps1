# Build only the optional Explorer component. No signer, trust, deployment or
# Explorer operations here. External binaries are staged under MagicExplorer/<identity version>.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$OutputDirectory,
    [Parameter(Mandatory)][string]$PackagePublisher,
    [Parameter(Mandatory)][ValidatePattern('^\d+\.\d+\.\d+\.\d+$')][version]$PackageVersion,
    [switch]$MakeUnsignedIdentity
)
$ErrorActionPreference='Stop'
$repo=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
. "$PSScriptRoot/owned-build-path.ps1"
$out=[IO.Path]::GetFullPath($OutputDirectory)
if(!(Test-MagicOwnedBuildPath -SourceRoot $repo -Path $out) -or (Test-Path -LiteralPath $out)){throw 'Choose a new ordinary output directory owned by this line.'}
if($PackagePublisher -notmatch '^CN=.+' -or $PackagePublisher -match '[\x00-\x1f]' -or $PackagePublisher.Length -gt 8192){throw 'Expected signing certificate subject.'}
[void][Security.Cryptography.X509Certificates.X500DistinguishedName]::new($PackagePublisher)
if($PackageVersion -gt [version]'65535.65535.65535.65535' -or $PackageVersion.Minor -gt 65535 -or
    $PackageVersion.Build -gt 65535 -or $PackageVersion.Revision -gt 65535 -or $PackageVersion.Major -lt 1){throw 'Invalid MSIX version. Use an independent increasing four-part identity version.'}
$src=Join-Path $repo 'src/native-package-entry'
$external=Join-Path $out 'external'
$identity=Join-Path $out 'identity'
foreach($folder in $external,$identity){[void][IO.Directory]::CreateDirectory($folder)}
$name='MagicCommunity.InterconnectExplorer'
$id='InterconnectExplorer'
$publisher=[Security.SecurityElement]::Escape($PackagePublisher)
$utf8=[Text.UTF8Encoding]::new($false)
# Use a distinct Win32 entry, leaving the two existing unpackaged executable manifests unchanged.
[IO.File]::WriteAllText("$out/identity.manifest",@"
<?xml version="1.0" encoding="utf-8"?>
<assembly xmlns="urn:schemas-microsoft-com:asm.v1" manifestVersion="1.0">
  <assemblyIdentity name="$name" version="$PackageVersion" processorArchitecture="amd64" type="win32"/>
  <msix xmlns="urn:schemas-microsoft-com:msix.v1" publisher="$publisher" packageName="$name" applicationId="$id"/>
</assembly>
"@,$utf8)
. "$PSScriptRoot/explorer-manifest.ps1"
$manifest=New-MagicExplorerManifest $repo $PackagePublisher $PackageVersion
$manifest.Save("$identity/AppxManifest.xml")
Copy-Item -LiteralPath "$repo/assets/community/update-app-icon.png" -Destination "$external/MagicInterconnect.png"
$vswhere=Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Microsoft Visual Studio/Installer/vswhere.exe'
$vs=(& $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath).Trim()
$msvc=(Get-ChildItem (Join-Path $vs 'VC/Tools/MSVC') -Directory|Sort-Object Name -Descending|Select-Object -First 1).FullName
$sdk=Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Windows Kits/10'
$version=(Get-ChildItem (Join-Path $sdk Include) -Directory|Where-Object {$_.Name -match '^10\.'}|Sort-Object Name -Descending|Select-Object -First 1).Name
$bin=Join-Path $sdk "bin/$version/x64"
$cl=Join-Path $msvc bin/Hostx64/x64/cl.exe
$saved=@{}
foreach($key in 'INCLUDE','LIB','TEMP','TMP','PATH'){$saved[$key]=[Environment]::GetEnvironmentVariable($key,'Process')}
Push-Location $out
try{
    $env:TEMP=$env:TMP=$out
    $env:PATH=$bin+';'+$env:PATH
    $env:INCLUDE=(Join-Path $msvc include)+';'+((@('ucrt','shared','um')|ForEach-Object {Join-Path $sdk "Include/$version/$_"}) -join ';')
    $env:LIB=(Join-Path $msvc lib/x64)+';'+(Join-Path $sdk "Lib/$version/ucrt/x64")+';'+(Join-Path $sdk "Lib/$version/um/x64")
    $options=@('/nologo','/std:c++20','/EHsc','/MT','/O2','/W4','/utf-8','/DUNICODE','/D_UNICODE','/guard:cf',"$src/interconnect-command.cpp")
    $libs=@('/DYNAMICBASE','/NXCOMPAT','/guard:cf','/DEPENDENTLOADFLAG:0x800','shlwapi.lib','ole32.lib','uuid.lib')
    & $cl @options /LD /Fo:command.obj /Fe:external\MagicInterconnectCommand.dll /link /IMPLIB:command.lib @libs *> command.log
    if($LASTEXITCODE){throw "DLL build failed. See $out/command.log"}
    & $cl @options /DMAGIC_EXPLORER_IDENTITY /Fo:identity.obj /Fe:external\MagicInterconnectIdentity.exe /link /SUBSYSTEM:WINDOWS /MANIFEST:EMBED /MANIFESTINPUT:identity.manifest @libs *> entry.log
    if($LASTEXITCODE){throw "Identity entry failed. See $out/entry.log"}
    & "$bin/mt.exe" -nologo '-inputresource:external\MagicInterconnectIdentity.exe;#1' '-out:embedded.xml' *> mt.log
    if($LASTEXITCODE){throw 'Missing executable manifest'}
    $embedded=([xml](Get-Content -Raw embedded.xml)).GetElementsByTagName('msix','urn:schemas-microsoft-com:msix.v1')
    if($embedded.Count -ne 1 -or $embedded[0].publisher -cne $PackagePublisher -or $embedded[0].packageName -cne $name -or $embedded[0].applicationId -cne $id){throw 'Embedded identity mismatch'}
    if($MakeUnsignedIdentity){
        # The SDK requires /nv for references to external content. No signing or registration.
        & "$bin/makeappx.exe" pack /d identity /nv /p MagicInterconnect.msix *> makeappx.log
        if($LASTEXITCODE){throw 'Sparse identity packaging failed'}
    }
    $files=@(Get-ChildItem external,identity -File)
    if($MakeUnsignedIdentity){$files+=Get-Item MagicInterconnect.msix}
    [ordered]@{identity=$name;application=$id;publisher=$PackagePublisher;version="$PackageVersion";arch='x64';minBuild=22000;
        packaged=[bool]$MakeUnsignedIdentity;signed=$false;registered=$false;
        files=@($files|ForEach-Object {Get-FileHash -LiteralPath $_.FullName})} | ConvertTo-Json -Depth 4 | Set-Content -Encoding utf8 build.json
}finally{
    Pop-Location
    foreach($key in $saved.Keys){[Environment]::SetEnvironmentVariable($key,$saved[$key],'Process')}
}
