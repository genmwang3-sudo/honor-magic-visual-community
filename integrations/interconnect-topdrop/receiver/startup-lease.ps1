# A bounded startup handoff, used only by the desktop's own launcher. Keeping
# that launcher alive preserves its process tree until authenticated adoption.
function Get-InterconnectStartupNonce([string]$Directory,[string]$Lease){
    $full=[IO.Path]::GetFullPath($Lease)
    if([IO.Path]::GetDirectoryName($full) -ine [IO.Path]::GetFullPath($Directory) -or [IO.Path]::GetFileName($full) -notmatch '^startup-([a-f0-9]{32})$'){throw 'Invalid startup lease'}
    $Matches[1]
}
function Wait-InterconnectStartupAdoption {
    param([string]$Lease,[string]$Nonce,[Parameter(Mandatory)]$Receiver,[int]$TimeoutMilliseconds=25000)
    $watch=[Diagnostics.Stopwatch]::StartNew()
    do {
        $Receiver.Refresh();if($Receiver.HasExited){throw 'Receiver exited before startup adoption'}
        $file=$Lease+'.adopt'
        if(Test-Path -LiteralPath $file){
            if((Get-Item -LiteralPath $file).Length -gt 128 -or [IO.File]::ReadAllText($file).Trim() -cne $Nonce){throw 'Invalid startup adoption'}
            return
        }
        Start-Sleep -Milliseconds ([Math]::Min(50,[Math]::Max(1,$TimeoutMilliseconds)))
    }while($watch.ElapsedMilliseconds -lt $TimeoutMilliseconds)
    throw 'Startup adoption timed out'
}
function Stop-InterconnectUnadoptedReceiver {
    param([Parameter(Mandatory)]$Receiver,[bool]$Adopted)
    if($Adopted){return}
    # Captured Process, never a later lookup by name/port or receiver.pid.
    $Receiver.Refresh();if(-not $Receiver.HasExited){$Receiver.Kill($true);$Receiver.WaitForExit()}
}
