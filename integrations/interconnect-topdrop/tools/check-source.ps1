param([string]$DotnetRoot)
$ErrorActionPreference='Stop'
$taskTree=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\..'))
if(!$DotnetRoot){$DotnetRoot=Join-Path $taskTree 'tools\dotnet'}
$sdk=Get-ChildItem -LiteralPath (Join-Path $DotnetRoot 'sdk') -Directory | Sort-Object Name | Select-Object -Last 1
$roslyn=Join-Path $sdk.FullName 'Roslyn\bincore'
[Reflection.Assembly]::LoadFrom((Join-Path $roslyn 'Microsoft.CodeAnalysis.dll'))|Out-Null
[Reflection.Assembly]::LoadFrom((Join-Path $roslyn 'Microsoft.CodeAnalysis.CSharp.dll'))|Out-Null
$references=@()
foreach($pack in @('Microsoft.NETCore.App.Ref','Microsoft.WindowsDesktop.App.Ref')){
    $version=Get-ChildItem -LiteralPath (Join-Path $DotnetRoot ('packs\'+$pack)) -Directory | Sort-Object Name | Select-Object -Last 1
    foreach($file in Get-ChildItem -LiteralPath (Join-Path $version.FullName 'ref\net10.0') -Filter '*.dll'){
        $references+=[Microsoft.CodeAnalysis.MetadataReference]::CreateFromFile($file.FullName)
    }
}
$implicit='global using System; global using System.Collections.Generic; global using System.Linq; global using System.Threading; global using System.Threading.Tasks;'
$source=[IO.File]::ReadAllText((Join-Path $taskTree 'src\MagicCommunity\InterconnectTopDrop.cs'))
$syntax=[Microsoft.CodeAnalysis.CSharp.CSharpSyntaxTree]::ParseText($implicit+[Environment]::NewLine+$source)
$options=[Microsoft.CodeAnalysis.CSharp.CSharpCompilationOptions]::new([Microsoft.CodeAnalysis.OutputKind]::DynamicallyLinkedLibrary)
$analysis=[Microsoft.CodeAnalysis.CSharp.CSharpCompilation]::Create('TopDropReadOnlyDiagnostics',[Microsoft.CodeAnalysis.SyntaxTree[]]@($syntax),[Microsoft.CodeAnalysis.MetadataReference[]]$references,$options)
# Diagnostics only: deliberately never call Emit, MSBuild, restore or dotnet build.
$errors=@($analysis.GetDiagnostics() | Where-Object Severity -eq 'Error')
if($errors.Count){$errors | ForEach-Object ToString;exit 1}
foreach($file in @('src\MagicCommunity\Program.cs','src\MagicCommunity\CompositionDesktopRuntime.cs')){
    $caller=[Microsoft.CodeAnalysis.CSharp.CSharpSyntaxTree]::ParseText([IO.File]::ReadAllText((Join-Path $taskTree $file)))
    $errors=@($caller.GetDiagnostics() | Where-Object Severity -eq 'Error')
    if($errors.Count){$errors | ForEach-Object ToString;exit 1}
}
Write-Output 'TopDrop C# syntax/type diagnostics passed. No assembly or package emitted.'
