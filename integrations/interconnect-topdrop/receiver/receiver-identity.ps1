$ErrorActionPreference='Stop'
function Update-InterconnectCertificate {
 param([Parameter(Mandatory)][string]$Directory,[Parameter(Mandatory)][string]$HostAddress,[DateTimeOffset]$Now=[DateTimeOffset]::UtcNow,[string]$ExpectedPeerId)
 $ip=[Net.IPAddress]::Parse($HostAddress);$p=$ip.GetAddressBytes()
 if($p.Length-ne 4-or-not($p[0]-eq 10-or$p[0]-eq 172-and$p[1]-ge 16-and$p[1]-le 31-or$p[0]-eq 192-and$p[1]-eq 168)){throw 'Only private IPv4 is supported'}
 $certPath=Join-Path $Directory 'server-cert.pem';$keyPath=Join-Path $Directory 'server-key.dpapi'
 if($ExpectedPeerId -and ($ExpectedPeerId -cnotmatch '^[a-f0-9]{64}$' -or !(Test-Path -LiteralPath $certPath -PathType Leaf) -or !(Test-Path -LiteralPath $keyPath -PathType Leaf))){throw 'Legacy receiver identity is missing or invalid.'}
 $entropy=[Text.Encoding]::UTF8.GetBytes('MagicCalendarLab-v2-CurrentUser')
 $rsa=[Security.Cryptography.RSA]::Create();$old=$null
 try{
  if(Test-Path -LiteralPath $keyPath){
   $encrypted=[Convert]::FromBase64String([IO.File]::ReadAllText($keyPath))
   $plain=[Security.Cryptography.ProtectedData]::Unprotect($encrypted,$entropy,[Security.Cryptography.DataProtectionScope]::CurrentUser)
   $rsa.ImportFromPem([Text.Encoding]::UTF8.GetString($plain));[Array]::Clear($plain,0,$plain.Length)
  }else{
   if($ExpectedPeerId-or(Test-Path -LiteralPath $certPath)-or(Test-Path -LiteralPath (Join-Path $Directory 'pairing-state-v2.json'))){throw 'Stored receiver identity is incomplete; do not replace an existing paired identity.'}
   $rsa.KeySize=2048
   $plain=[Text.Encoding]::UTF8.GetBytes($rsa.ExportPkcs8PrivateKeyPem())
   try{$encrypted=[Security.Cryptography.ProtectedData]::Protect($plain,$entropy,[Security.Cryptography.DataProtectionScope]::CurrentUser)}finally{[Array]::Clear($plain,0,$plain.Length)}
   [IO.File]::WriteAllText($keyPath,[Convert]::ToBase64String($encrypted))
  }
  if($ExpectedPeerId -and [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($rsa.ExportSubjectPublicKeyInfo())).ToLowerInvariant() -cne $ExpectedPeerId){throw 'Stored receiver key does not match the expected legacy receiver identity.'}
  if(Test-Path -LiteralPath $certPath){
   $old=[Security.Cryptography.X509Certificates.X509Certificate2]::CreateFromPem([IO.File]::ReadAllText($certPath))
   $public=[Security.Cryptography.X509Certificates.RSACertificateExtensions]::GetRSAPublicKey($old)
   try{if([Convert]::ToHexString($public.ExportSubjectPublicKeyInfo())-cne[Convert]::ToHexString($rsa.ExportSubjectPublicKeyInfo())){throw 'Stored receiver certificate does not match its protected key.'}}finally{$public.Dispose()}
   # The IP address is transport metadata. A pinned peer can keep the exact old
   # certificate across address changes; renew only when its lifetime requires it.
   if($old.NotAfter.ToUniversalTime()-gt$Now.UtcDateTime.AddDays(1)){return @{renewed=$false;peerId=[Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($rsa.ExportSubjectPublicKeyInfo())).ToLowerInvariant()}}
  }
  $request=[Security.Cryptography.X509Certificates.CertificateRequest]::new('CN=Magic Interconnect',$rsa,[Security.Cryptography.HashAlgorithmName]::SHA256,[Security.Cryptography.RSASignaturePadding]::Pkcs1)
  $san=[Security.Cryptography.X509Certificates.SubjectAlternativeNameBuilder]::new();$san.AddIpAddress($ip);$request.CertificateExtensions.Add($san.Build())
  $request.CertificateExtensions.Add([Security.Cryptography.X509Certificates.X509BasicConstraintsExtension]::new($false,$false,0,$true))
  $cert=$request.CreateSelfSigned($Now.AddMinutes(-10),$Now.AddDays(90))
  try{$temporary=$certPath+'.pending';[IO.File]::WriteAllText($temporary,$cert.ExportCertificatePem());[IO.File]::Move($temporary,$certPath,$true)}finally{$cert.Dispose()}
  return @{renewed=$true;peerId=[Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($rsa.ExportSubjectPublicKeyInfo())).ToLowerInvariant()}
 }finally{if($old){$old.Dispose()};$rsa.Dispose()}
}
