# Parse public apksigner output only AFTER the caller verified its exit code.
function Convert-MagicApkSignerOutput {
    param([Parameter(Mandatory)][string[]]$VerifiedOutput)
    $records=@([regex]::Matches(($VerifiedOutput -join "`n"),'(?m)^(?:(?:V[0-9]+(?:\.[0-9]+)? )?Signer(?: #(?<index>[0-9]+))?):? certificate SHA-256 digest: (?<sha>[0-9a-fA-F]{64})\r?$'))
    if($records.Count -ne 1 -or ($records[0].Groups['index'].Success -and $records[0].Groups['index'].Value -cne '1')){
        throw 'Expected exactly one verified APK signer; multiple signer records are not accepted.'
    }
    return $records[0].Groups['sha'].Value.ToUpperInvariant()
}
