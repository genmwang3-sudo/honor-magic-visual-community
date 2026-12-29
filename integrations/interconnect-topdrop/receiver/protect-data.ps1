param([ValidateSet('Protect','Unprotect')][string]$Operation)
$ErrorActionPreference='Stop'
# Secrets use stdin/stdout between local processes, never command-line arguments or logs.
$text=[Console]::In.ReadToEnd()
if($text.Length -gt 1000000) { throw 'Input exceeds credential limit' }
$entropy=[Text.Encoding]::UTF8.GetBytes('MagicCalendarLab-v2-CurrentUser')
if($Operation -eq 'Protect') {
    $bytes=[Text.Encoding]::UTF8.GetBytes($text)
    $protected=[Security.Cryptography.ProtectedData]::Protect($bytes,$entropy,[Security.Cryptography.DataProtectionScope]::CurrentUser)
    [Console]::Out.Write([Convert]::ToBase64String($protected))
} else {
    $bytes=[Convert]::FromBase64String($text.Trim())
    $plain=[Security.Cryptography.ProtectedData]::Unprotect($bytes,$entropy,[Security.Cryptography.DataProtectionScope]::CurrentUser)
    [Console]::Out.Write([Text.Encoding]::UTF8.GetString($plain))
}
