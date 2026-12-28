param([Parameter(Mandatory)][ValidateSet('Status','RefreshPairing','Revoke','Stop','OfferFile')][string]$Action,[string]$SessionName='phone-session-v3',[string]$FilePath)
$ErrorActionPreference='Stop'
if($SessionName -notmatch '^[a-zA-Z0-9-]{1,64}$'){throw 'Invalid session name'}
$directory=Join-Path $PSScriptRoot ('live-private\'+$SessionName)
if($Action -eq 'Status'){Get-Content -LiteralPath (Join-Path $directory 'status.json');return}
$encrypted=[Convert]::FromBase64String([IO.File]::ReadAllText((Join-Path $directory 'control-key.dpapi')))
$entropy=[Text.Encoding]::UTF8.GetBytes('MagicCalendarLab-v2-CurrentUser')
$plain=[Security.Cryptography.ProtectedData]::Unprotect($encrypted,$entropy,[Security.Cryptography.DataProtectionScope]::CurrentUser)
$nonce=[Text.Encoding]::UTF8.GetString($plain);$requestId=[Guid]::NewGuid().ToString()
$pending=Join-Path $directory ('control-request.pending-'+$requestId)
$request=@{requestId=$requestId;nonce=$nonce;action=$Action}
if($Action -eq 'OfferFile'){if(!$FilePath){throw 'Choose a file first'};$selected=Get-Item -LiteralPath $FilePath;if($selected.PSIsContainer){throw 'Select one file, not a directory'};$request.filePath=$selected.FullName}
$requestBytes=[Text.Encoding]::UTF8.GetBytes(($request|ConvertTo-Json -Compress))
$protectedRequest=[Security.Cryptography.ProtectedData]::Protect($requestBytes,$entropy,[Security.Cryptography.DataProtectionScope]::CurrentUser)
[IO.File]::WriteAllText($pending,(@{protected=[Convert]::ToBase64String($protectedRequest)}|ConvertTo-Json -Compress))
[IO.File]::Move($pending,(Join-Path $directory 'control-request.json'),$true)
$deadline=[DateTime]::UtcNow.AddSeconds($(if($Action -eq 'OfferFile'){1800}else{20}))
while([DateTime]::UtcNow -lt $deadline){
    Start-Sleep -Milliseconds 250
    $resultFile=Join-Path $directory 'control-result.json'
    if(Test-Path -LiteralPath $resultFile){
        try{$result=Get-Content -LiteralPath $resultFile -Raw|ConvertFrom-Json}catch{continue}
        if($result.requestId -eq $requestId){
            if($result.result -ne 'ok'){throw "Receiver rejected command: $($result.result)"}
            Write-Output "$Action acknowledged by this receiver."
            if($Action -eq 'RefreshPairing'){Write-Output "Refresh the local page: $(Join-Path $directory 'start-here.html')"}
            if($Action -eq 'OfferFile'){Get-Content -LiteralPath (Join-Path $directory 'last-offer.json');Write-Output 'On the phone, open File Transfer and refresh the PC file list.'}
            return
        }
    }
}
throw 'No matching receiver acknowledgment. No process was killed. Check receiver status/logs.'
