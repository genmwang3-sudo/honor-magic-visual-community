param([Parameter(Mandatory)][ValidateSet('Offer','Check')][string]$Action)
$ErrorActionPreference='Stop'
$session=Join-Path $PSScriptRoot 'live-private\phone-session-v3'
if(!(Test-Path -LiteralPath $session)){throw '请先启动本目录的接收端并配对手机。'}
$folder=Join-Path $session 'speed-check'
$sample=Join-Path $folder 'Magic-Transfer-32MiB.bin'
$mark=Join-Path $folder 'trial.json'
if($Action -eq 'Offer'){
    $status=Get-Content -LiteralPath (Join-Path $session 'status.json') -Raw | ConvertFrom-Json
    if(!$status.running -or !$status.paired){throw '请先启动接收端并完成配对。'}
    [IO.Directory]::CreateDirectory($folder)|Out-Null
    if(!(Test-Path -LiteralPath $sample)){
        $pending=Join-Path $folder ('sample-'+[Guid]::NewGuid()+'.tmp')
        $out=[IO.File]::Open($pending,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write,[IO.FileShare]::None)
        $rng=[Security.Cryptography.RandomNumberGenerator]::Create()
        try{
            $bytes=[byte[]]::new(65536)
            for($i=0;$i -lt 512;$i++){$rng.GetBytes($bytes);$out.Write($bytes,0,$bytes.Length)}
            $out.Flush($true)
        }finally{$out.Dispose();$rng.Dispose()}
        [IO.File]::Move($pending,$sample)
    }
    if((Get-Item -LiteralPath $sample).Length -ne 32MB){throw '测速样本大小异常，请使用新的测试目录。'}
    $hash=(Get-FileHash -LiteralPath $sample -Algorithm SHA256).Hash.ToLowerInvariant()
    $trial=@{startedAt=[DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds();size=32MB;sha256=$hash}
    & (Join-Path $PSScriptRoot 'manage-lab.ps1') -Action OfferFile -FilePath $sample
    $tmp=$mark+'.'+[Guid]::NewGuid()+'.tmp'
    [IO.File]::WriteAllText($tmp,($trial|ConvertTo-Json))
    [IO.File]::Move($tmp,$mark,$true)
    Write-Output "32 MiB 已提供，SHA-256 为 $hash"
    Write-Output '请在手机接收并另存，再发送同一文件。'
    return
}
if(!(Test-Path -LiteralPath $mark)){throw '请先运行“准备测速文件”。'}
$trial=Get-Content -LiteralPath $mark -Raw | ConvertFrom-Json
$incoming=Join-Path $session 'received-files'
foreach($record in Get-ChildItem -LiteralPath $incoming -Filter '*.json' -File){
    $m=Get-Content -LiteralPath $record.FullName -Raw | ConvertFrom-Json
    if(!$m.complete -or $m.completedAt -lt $trial.startedAt -or $m.size -ne $trial.size -or $m.sha256 -ne $trial.sha256){continue}
    if($m.id+'.json' -ne $record.Name -or $m.id -notmatch '^[0-9a-fA-F-]{36}$' -or
        $m.name -ne [IO.Path]::GetFileName($m.name) -or $m.name -match '[\\/:]|\.\.'){continue}
    $actualPath=Join-Path (Join-Path $incoming $m.id) $m.name
    if($m.savedName){
        if($m.savedName -ne [IO.Path]::GetFileName($m.savedName) -or $m.savedName -match '[\\/:]|\.\.'){continue}
        $downloads=& (Join-Path $PSScriptRoot 'known-downloads.ps1')
        $actualPath=Join-Path $downloads $m.savedName
    }
    $actual=Get-Item -LiteralPath $actualPath
    $hash=(Get-FileHash -LiteralPath $actual.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
    if($actual.Length -ne $trial.size -or $hash -ne $trial.sha256){throw '回传文件的实际大小或完整 SHA-256 不一致。'}
    Write-Output "本轮往返校验通过：$($actual.Length) 字节，SHA-256 $hash"
    return
}
throw '尚未找到本轮回传的完整文件，请在手机发送另存的同一份文件后再校验。'
