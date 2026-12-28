function New-MagicExplorerManifest([string]$Source,[string]$PackagePublisher,[version]$PackageVersion) {
$src=Join-Path $Source 'src/native-package-entry'
$name='MagicCommunity.InterconnectExplorer'
$id='InterconnectExplorer'
$publisher=[Security.SecurityElement]::Escape($PackagePublisher)
[xml]$fragment=Get-Content -LiteralPath "$src/interconnect-extensions.xml" -Raw -Encoding utf8
[xml]$manifest=@"
<?xml version="1.0" encoding="utf-8"?>
<Package xmlns="http://schemas.microsoft.com/appx/manifest/foundation/windows10"
    xmlns:uap="http://schemas.microsoft.com/appx/manifest/uap/windows10"
    xmlns:uap10="http://schemas.microsoft.com/appx/manifest/uap/windows10/10"
    xmlns:rescap="http://schemas.microsoft.com/appx/manifest/foundation/windows10/restrictedcapabilities"
    xmlns:com="http://schemas.microsoft.com/appx/manifest/com/windows10"
    xmlns:desktop4="http://schemas.microsoft.com/appx/manifest/desktop/windows10/4"
    xmlns:desktop5="http://schemas.microsoft.com/appx/manifest/desktop/windows10/5"
    IgnorableNamespaces="uap uap10 rescap com desktop4 desktop5">
  <Identity Name="$name" Publisher="$publisher" Version="$PackageVersion" ProcessorArchitecture="x64"/>
  <Properties>
    <DisplayName>互联</DisplayName>
    <PublisherDisplayName>Magic 视界社区版</PublisherDisplayName>
    <Logo>MagicInterconnect.png</Logo>
    <uap10:AllowExternalContent>true</uap10:AllowExternalContent>
  </Properties>
  <Resources><Resource Language="zh-CN"/></Resources>
  <Dependencies><TargetDeviceFamily Name="Windows.Desktop" MinVersion="10.0.22000.0" MaxVersionTested="10.0.26100.0"/></Dependencies>
  <Capabilities>
    <rescap:Capability Name="runFullTrust"/>
    <rescap:Capability Name="unvirtualizedResources"/>
  </Capabilities>
  <Applications>
    <Application Id="$id" Executable="MagicInterconnectIdentity.exe" uap10:RuntimeBehavior="win32App" uap10:TrustLevel="mediumIL">
      <uap:VisualElements AppListEntry="none" DisplayName="互联" Description="Magic 视界社区版文件互传"
         BackgroundColor="transparent" Square150x150Logo="MagicInterconnect.png" Square44x44Logo="MagicInterconnect.png"/>
    </Application>
  </Applications>
</Package>
"@
[void]$manifest.Package.Applications.Application.AppendChild($manifest.ImportNode($fragment.DocumentElement,$true))
return $manifest
}
