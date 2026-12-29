# Windows PowerShell 5.1. Called only from a digest-pinned optional Inno entry.
param([ValidateSet('Deploy','Remove')][string]$ExplorerAction,[string]$ExplorerRoot,[string]$ExplorerInventoryHash)

function Test-ExplorerOwned($Item,$Spec) {
    return $null -ne $Item -and $Item.FullName -ceq $Spec.FullName -and
        $Item.Family -ceq $Spec.Family -and $Item.Publisher -ceq $Spec.Publisher -and
        $Item.Location -ieq $Spec.Location -and $Item.Sid -ceq $Spec.Sid
}

# Read again immediately before a destructive action. Never use a name wildcard,
# an all-users query, forced process termination or a forced version downgrade.
function Invoke-ExplorerChange($Operation,$Candidate,$Backend) {
    $before=& $Backend.Read
    $old=$null
    if($before){
        if($before.Family -cne $Candidate.Family -or $before.Publisher -cne $Candidate.Publisher -or
            $before.Sid -cne $Candidate.Sid -or [version]$before.Version -gt [version]$Candidate.Version){return 'Conflict'}
        $old=if($before.Version -ceq $Candidate.Version){$Candidate}else{& $Backend.Previous $before.Version}
        if(!$old -or $old.Family -cne $Candidate.Family -or !(Test-ExplorerOwned $before $old)){return 'Conflict'}
    }
    if($Operation -eq 'Remove'){
        if(!$before){return 'Absent'}
        if(!(Test-ExplorerOwned (& $Backend.Read) $old)){return 'Changed'}
        & $Backend.Remove $old
        if(& $Backend.Read){return 'RemovePending'}
        return 'Removed'
    }
    if($Operation -ne 'Deploy'){throw 'Unexpected action'}
    if($before -and $before.Version -ceq $Candidate.Version){
        if($before.Healthy){return 'Current'}
        return 'NeedsRepair'
    }
    $again=& $Backend.Read
    if(($old -and !(Test-ExplorerOwned $again $old)) -or (!$old -and $again)){return 'Changed'}
    try{& $Backend.Add $Candidate}catch [TimeoutException]{return 'Pending'}catch{} # A lost response is not a reason to replay.
    $after=& $Backend.Read
    if(Test-ExplorerOwned $after $Candidate){
        if($after.Healthy){return 'Deployed'}
        $check=& $Backend.Read
        if(!(Test-ExplorerOwned $check $Candidate)){return 'Changed'}
        if($check.Healthy){return 'Deployed'}
        & $Backend.Remove $Candidate
        $after=& $Backend.Read
    }
    if($old -and (Test-ExplorerOwned $after $old) -and $after.Healthy){return 'Retained'}
    if($after){return 'Changed'}
    if($old -and $before.Healthy -and !(& $Backend.Read)){
        try{& $Backend.Add $old}catch{}
        $restored=& $Backend.Read
        if((Test-ExplorerOwned $restored $old) -and $restored.Healthy){return 'Restored'}
    }
    return 'ClassicOnly'
}

function Assert-ExplorerTree([string]$Path){
    if($Path -notmatch '^[a-z]:\\' -or $Path.Substring(2).Contains(':') -or
       [IO.Path]::GetFullPath($Path) -ine $Path -or $Path -match '[ .](\\|$)' -or
       [IO.DriveInfo]::new($Path.Substring(0,3)).DriveType -ne 'Fixed'){throw 'Invalid root'}
    for($p=$Path;$p;$p=[IO.Path]::GetDirectoryName($p)){
        if([IO.File]::GetAttributes($p) -band [IO.FileAttributes]::ReparsePoint){throw 'Linked path'}
    }
}
function Read-ExplorerSpec($Base,$Version,$Sid,$ExpectedHash,[switch]$Removal) {
    if($Version -cnotmatch '^[1-9]\d{0,4}(\.\d{1,5}){3}$' -or ([version]$Version).ToString() -cne $Version){throw 'Invalid version'}
    $folder=Join-Path $Base "MagicExplorer\$Version"
    Assert-ExplorerTree $folder
    $index=Join-Path $folder 'extension.json'
    Assert-ExplorerTree $index
    if((Get-Item -LiteralPath $index).Length -gt 16384 -or
        ($ExpectedHash -and (Get-FileHash -LiteralPath $index).Hash -cne $ExpectedHash)){throw 'Invalid inventory'}
    $data=Get-Content -Raw -LiteralPath $index -Encoding UTF8|ConvertFrom-Json
    if($data.Protocol -cne 'Magic.Explorer/1' -or $data.Version -cne $Version -or
       $data.Family -cnotmatch '^MagicCommunity\.InterconnectExplorer_[a-z0-9]{13}$' -or
       $data.Publisher -cnotmatch '^CN=.+$' -or $data.Signer -cnotmatch '^[A-F0-9]{64}$'){throw 'Invalid identity'}
    foreach($leaf in 'MagicInterconnect.msix','MagicInterconnect.png','MagicInterconnectIdentity.exe','MagicInterconnectCommand.dll'){
        if($data.Files.$leaf -cnotmatch '^[A-F0-9]{64}$'){throw 'Invalid digest'}
        # Removal does not load the optional binaries. The pinned descriptor
        # plus the live package identity and user location suffice for cleanup.
        if($Removal -and $ExpectedHash){continue}
        $path=Join-Path $folder $leaf
        Assert-ExplorerTree $path
        if((Get-FileHash -LiteralPath $path).Hash -cne $data.Files.$leaf){throw 'Invalid file'}
    }
    $publisherId=$data.Family.Split('_')[1]
    [pscustomobject]@{Location=$folder;Family=$data.Family;Publisher=$data.Publisher;Sid=$Sid;Version=$Version
        FullName="MagicCommunity.InterconnectExplorer_$($Version)_x64__$publisherId";Signer=$data.Signer;Files=$data.Files}
}
function Assert-ExplorerSigner([string]$Path,[string]$Hash,[string]$Publisher){
    $signature=Get-AuthenticodeSignature -LiteralPath $Path
    if($signature.Status -ne 'Valid' -or $signature.SignerCertificate.Subject -cne $Publisher){throw 'Invalid signature'}
    $sha=[Security.Cryptography.SHA256]::Create()
    try{$actual=[BitConverter]::ToString($sha.ComputeHash($signature.SignerCertificate.RawData)).Replace('-','')}
    finally{$sha.Dispose()}
    if($actual -cne $Hash){throw 'Wrong signer'}
}

function Initialize-ExplorerApi {
    Add-Type -TypeDefinition @"
using System;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Security.Principal;
using System.Text;
public static class MagicExplorerApi {
    [DllImport("user32.dll")] static extern IntPtr GetShellWindow();
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr window, out int pid);
    [DllImport("advapi32.dll")] static extern bool OpenProcessToken(IntPtr process, uint access, out IntPtr token);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr h);
    [DllImport("kernelbase.dll", CharSet=CharSet.Unicode, ExactSpelling=true)]
    static extern int GetPackagePathByFullName2(string name, int type, ref uint size, StringBuilder path);
    public static string UserLocation(string name) {
        // PackagePathType_UserExternal. Never accept a machine registration or install path.
        var path=new StringBuilder(32768);
        uint length=(uint)path.Capacity;
        if(GetPackagePathByFullName2(name,4,ref length,path)!=0)throw new InvalidOperationException();
        return path.ToString().TrimEnd('\\');
    }
    public static string InteractiveSid() {
        int pid; IntPtr token;
        if(GetWindowThreadProcessId(GetShellWindow(),out pid)==0)throw new InvalidOperationException();
        using(var shell=Process.GetProcessById(pid))
        using(var self=Process.GetCurrentProcess())
        using(var current=WindowsIdentity.GetCurrent()){
            if(self.SessionId==0 || shell.SessionId!=self.SessionId || !OpenProcessToken(shell.Handle,8,out token))
                throw new InvalidOperationException();
            try{
                using(var identity=new WindowsIdentity(token)){
                    if(!identity.User.Equals(current.User))throw new InvalidOperationException();
                    return current.User.Value;
                }
            }finally{CloseHandle(token);}
        }
    }
}
"@
}

function Invoke-ExplorerOperation($Package,$Path,$Remove){
    # Use an isolated system Appx runspace. On timeout the result is unknown,
    # so never issue a compensating removal or a second deployment.
    $ps=[PowerShell]::Create()
    $null=$ps.AddCommand('Import-Module').AddParameter('Name',(Join-Path $PSHOME 'Modules\Appx\Appx.psd1')).AddParameter('ErrorAction','Stop').AddStatement()
    if($Remove){
        $null=$ps.AddCommand('Appx\Remove-AppxPackage').AddParameter('Package',$Package)
    }else{
        $null=$ps.AddCommand('Appx\Add-AppxPackage').AddParameter('Path',$Package).AddParameter('ExternalLocation',$Path)
    }
    $null=$ps.AddParameter('ErrorAction','Stop')
    $job=$ps.BeginInvoke()
    if(!$job.AsyncWaitHandle.WaitOne(20000)){
        try{$null=$ps.BeginStop($null,$null)}catch{}
        throw [TimeoutException]::new()
    }
    try{
        $null=$ps.EndInvoke($job)
        if($ps.HadErrors){throw 'Deployment failed'}
    }finally{$ps.Dispose()}
}

function Invoke-InstalledExplorer {
    if([Runtime.InteropServices.RuntimeInformation]::OSArchitecture.ToString() -cne 'X64'){throw 'Unsupported architecture'}
    if([Environment]::OSVersion.Version.Build -lt 22000){return 'Absent'}
    if(!$ExplorerAction -or $ExplorerInventoryHash -cnotmatch '^[0-9A-F]{64}$' -or
       ![Environment]::Is64BitProcess){throw 'Unsupported'}
    $key='HKEY_LOCAL_MACHINE\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\{80B5D4B1-E952-4B68-B38A-368DC145B09F}_is1'
    $registered=[Microsoft.Win32.Registry]::GetValue($key,'InstallLocation','')
    if(!$registered -or $registered.TrimEnd('\') -ine $ExplorerRoot){throw 'Invalid installation'}
    Assert-ExplorerTree (Join-Path $ExplorerRoot 'MagicNativeEntry.exe')
    Initialize-ExplorerApi
    $sid=[MagicExplorerApi]::InteractiveSid()
    $target=Read-ExplorerSpec $ExplorerRoot (Split-Path -Leaf $PSScriptRoot) $sid $ExplorerInventoryHash -Removal:($ExplorerAction -eq 'Remove')
    if($target.Location -ine $PSScriptRoot){throw 'Unexpected directory'}
    Import-Module (Join-Path $PSHOME 'Modules\Appx\Appx.psd1') -ErrorAction Stop
    $backend=@{
        Read={
            $items=@(Appx\Get-AppxPackage -Name 'MagicCommunity.InterconnectExplorer' -ErrorAction Stop)
            if(!$items.Count){return}
            if($items.Count -ne 1){throw 'Ambiguous'}
            $p=$items[0]
            if($p.Name -cne 'MagicCommunity.InterconnectExplorer' -or $p.IsDevelopmentMode -or
               $p.IsFramework -or $p.IsResourcePackage -or $p.PackageFamilyName -cne $target.Family){throw 'Not owned'}
            [pscustomobject]@{FullName=$p.PackageFullName;Family=$p.PackageFamilyName;Publisher=$p.Publisher
                Sid=$sid;Version=$p.Version.ToString();Healthy=([string]$p.Status -eq 'Ok')
                Location=[MagicExplorerApi]::UserLocation($p.PackageFullName)}
        }
        Previous={param($v) Read-ExplorerSpec $ExplorerRoot $v $sid $null}
        Add={param($spec)
            foreach($leaf in 'MagicInterconnect.msix','MagicInterconnectIdentity.exe','MagicInterconnectCommand.dll'){
                $file=Join-Path $spec.Location $leaf
                Assert-ExplorerSigner $file $spec.Signer $spec.Publisher
            }
            Invoke-ExplorerOperation (Join-Path $spec.Location 'MagicInterconnect.msix') $spec.Location $false
        }
        Remove={param($spec) Invoke-ExplorerOperation $spec.FullName $null $true}
    }
    Invoke-ExplorerChange $ExplorerAction $target $backend
}

if($MyInvocation.InvocationName -ne '.'){
    $ErrorActionPreference='Stop'
    try{
        $status=Invoke-InstalledExplorer
        if($status -in 'Deployed','Current','Removed','Absent'){exit 0}
        if($status -in 'Retained','Restored'){exit 10}
        if($status -in 'Conflict','Changed'){exit 11}
        exit 12
    }catch{exit 13}
}
