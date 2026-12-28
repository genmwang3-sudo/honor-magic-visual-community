# Validate real, owned artifact paths without following output junctions.
function Test-MagicOwnedBuildPath {
    param([Parameter(Mandatory)][string]$SourceRoot,[Parameter(Mandatory)][string]$Path,[string]$LegacyRoot)
    try {
        $repo=[IO.Path]::GetFullPath($SourceRoot).TrimEnd('\','/')
        $output=[IO.Path]::GetFullPath($Path)
        $workspace=Join-Path $repo 'tools/workspace/Workspace.ps1'
        if(Test-Path -LiteralPath $workspace){
            . $workspace
            if(Test-MagicWorkspaceOutput -CheckoutRoot $repo -OutputDirectory $output){return $true}
        }
        $legacy=if($LegacyRoot){[IO.Path]::GetFullPath($LegacyRoot).TrimEnd('\','/')}else{Join-Path $repo 'artifacts'}
        if($legacy -ine $repo -and -not $legacy.StartsWith($repo+'\',[StringComparison]::OrdinalIgnoreCase)){return $false}
        if(-not $output.StartsWith($legacy+'\',[StringComparison]::OrdinalIgnoreCase)){return $false}
        $cursor=$output
        while($cursor){
            if((Test-Path -LiteralPath $cursor)-and((Get-Item -LiteralPath $cursor -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)){return $false}
            if($cursor -ieq $repo){return $true}
            $cursor=[IO.Path]::GetDirectoryName($cursor)
        }
        return $false
    }catch{return $false}
}
