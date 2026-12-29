$ErrorActionPreference = 'Stop'
# Creates a throwaway localhost certificate in this experiment. Does not touch certificate stores.
$rsa = [System.Security.Cryptography.RSA]::Create(2048)
$request = [System.Security.Cryptography.X509Certificates.CertificateRequest]::new('CN=Magic Calendar Local Experiment', $rsa, [System.Security.Cryptography.HashAlgorithmName]::SHA256, [System.Security.Cryptography.RSASignaturePadding]::Pkcs1)
$san = [System.Security.Cryptography.X509Certificates.SubjectAlternativeNameBuilder]::new()
$san.AddDnsName('localhost')
$san.AddIpAddress([System.Net.IPAddress]::Loopback)
$request.CertificateExtensions.Add($san.Build())
$request.CertificateExtensions.Add([System.Security.Cryptography.X509Certificates.X509BasicConstraintsExtension]::new($false,$false,0,$true))
$certificate = $request.CreateSelfSigned([DateTimeOffset]::UtcNow.AddMinutes(-5),[DateTimeOffset]::UtcNow.AddDays(7))
$directory = if($env:MAGIC_TEST_ARTIFACTS){$env:MAGIC_TEST_ARTIFACTS}else{Join-Path $PSScriptRoot 'test-artifacts'}
[System.IO.Directory]::CreateDirectory($directory) | Out-Null
[System.IO.File]::WriteAllText((Join-Path $directory 'localhost-cert.pem'),$certificate.ExportCertificatePem())
[System.IO.File]::WriteAllText((Join-Path $directory 'localhost-key.pem'),$rsa.ExportPkcs8PrivateKeyPem())
$certificate.Dispose()
$rsa.Dispose()
Write-Output 'Created temporary localhost-only test certificate; no trust store change.'
