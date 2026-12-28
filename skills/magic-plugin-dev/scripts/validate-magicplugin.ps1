param(
    [Parameter(Mandatory = $true)]
    [string]$Path
)

$ErrorActionPreference = 'Stop'

function Fail([string]$Message) {
    Write-Error "VALIDATE_FAILED: $Message" -ErrorAction Continue
    exit 1
}

function Assert-UniqueKeys([System.Text.Json.JsonElement]$Element, [string]$Context) {
    $seen = [System.Collections.Generic.HashSet[string]]::new([System.StringComparer]::Ordinal)
    foreach ($prop in $Element.EnumerateObject()) {
        if (-not $seen.Add($prop.Name)) {
            Fail "$Context contains duplicate key '$($prop.Name)'."
        }
    }
}

function Assert-AllowedKeys([System.Text.Json.JsonElement]$Element, [string[]]$Allowed, [string]$Context) {
    $set = [System.Collections.Generic.HashSet[string]]::new([System.StringComparer]::Ordinal)
    foreach ($k in $Allowed) { [void]$set.Add($k) }
    foreach ($prop in $Element.EnumerateObject()) {
        if (-not $set.Contains($prop.Name)) {
            Fail "$Context contains disallowed field '$($prop.Name)'."
        }
    }
}

function Assert-ValidId([string]$Value, [string]$Context) {
    if ([string]::IsNullOrEmpty($Value) -or $Value -cnotmatch '^[a-z][a-z0-9_.-]{0,95}\z') {
        Fail "$Context has invalid identifier '$Value'."
    }
}

function Assert-NoControlChars([string]$Value, [int]$MaxLen, [string]$Context) {
    if ($null -eq $Value) { Fail "$Context must be a non-null string." }
    if ($Value.Length -gt $MaxLen) { Fail "$Context exceeds max length $MaxLen." }
    foreach ($ch in $Value.ToCharArray()) {
        if ([char]::IsControl($ch)) {
            Fail "$Context contains disallowed control character (U+$(([int]$ch).ToString('X4')))."
        }
    }
}

if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
    Fail "File not found: $Path"
}

$item = Get-Item -LiteralPath $Path
if (($item.Attributes -band [System.IO.FileAttributes]::ReparsePoint) -ne 0) {
    Fail "Plugin file must be a regular file, not a reparse point/link."
}

$bytes = [System.IO.File]::ReadAllBytes($item.FullName)
if ($bytes.Length -lt 1 -or $bytes.Length -gt 65536) {
    Fail "File size must be between 1 and 65536 bytes (actual: $($bytes.Length))."
}

$utf8Strict = [System.Text.UTF8Encoding]::new($false, $true)
try {
    $jsonText = $utf8Strict.GetString($bytes)
} catch {
    Fail "File is not valid UTF-8: $($_.Exception.Message)"
}

$docOptions = [System.Text.Json.JsonDocumentOptions]::new()
$docOptions.MaxDepth = 24
try {
    $doc = [System.Text.Json.JsonDocument]::Parse($jsonText, $docOptions)
} catch {
    Fail "Invalid JSON: $($_.Exception.Message)"
}

try {
    $root = $doc.RootElement
    if ($root.ValueKind -ne [System.Text.Json.JsonValueKind]::Object) {
        Fail "Root JSON value must be an object."
    }
    Assert-UniqueKeys $root 'root'

    $protoProp = [System.Text.Json.JsonElement]::new()
    if (-not $root.TryGetProperty('protocol', [ref]$protoProp) -or $protoProp.ValueKind -ne [System.Text.Json.JsonValueKind]::String) {
        Fail "Missing or non-string 'protocol' field."
    }
    $protocol = $protoProp.GetString()

    if ($protocol -ceq 'Magic.CardPlugin/1') {
        Assert-AllowedKeys $root @('protocol', 'category', 'id', 'displayName') 'Magic.CardPlugin/1 root'
        $expected = [ordered]@{
            protocol    = 'Magic.CardPlugin/1'
            category    = 'card'
            id          = 'system.encodeck'
            displayName = 'EncoDeck'
        }
        foreach ($kv in $expected.GetEnumerator()) {
            $el = [System.Text.Json.JsonElement]::new()
            if (-not $root.TryGetProperty($kv.Key, [ref]$el)) {
                Fail "Missing required card field '$($kv.Key)'."
            }
            if ($el.ValueKind -ne [System.Text.Json.JsonValueKind]::String) {
                Fail "Card field '$($kv.Key)' must be a string."
            }
            if ($el.GetString() -cne $kv.Value) {
                Fail "Card field '$($kv.Key)' must be exactly '$($kv.Value)' (actual: '$($el.GetString())')."
            }
        }
        Write-Output 'VALIDATE_OK'
        exit 0
    }

    if ($protocol -ceq 'Magic.ToolbarExtension/1') {
        Assert-AllowedKeys $root @('protocol', 'category', 'id', 'displayName', 'content') 'Magic.ToolbarExtension/1 root'

        $catEl = [System.Text.Json.JsonElement]::new()
        if ($root.TryGetProperty('category', [ref]$catEl)) {
            if ($catEl.ValueKind -ne [System.Text.Json.JsonValueKind]::String -or $catEl.GetString() -cne 'toolbar') {
                Fail "Field 'category' must be 'toolbar' when present."
            }
        }

        $idEl = [System.Text.Json.JsonElement]::new()
        if (-not $root.TryGetProperty('id', [ref]$idEl) -or $idEl.ValueKind -ne [System.Text.Json.JsonValueKind]::String) {
            Fail "Missing or non-string 'id' field."
        }
        $id = $idEl.GetString()
        Assert-ValidId $id 'root.id'
        if (-not $id.StartsWith('local.', [System.StringComparison]::Ordinal)) {
            Fail "Static toolbar plugin 'id' must start with 'local.' (actual: '$id')."
        }

        $nameEl = [System.Text.Json.JsonElement]::new()
        if (-not $root.TryGetProperty('displayName', [ref]$nameEl) -or $nameEl.ValueKind -ne [System.Text.Json.JsonValueKind]::String) {
            Fail "Missing or non-string 'displayName' field."
        }
        $displayName = $nameEl.GetString()
        if ([string]::IsNullOrWhiteSpace($displayName)) {
            Fail "'displayName' must not be blank."
        }
        Assert-NoControlChars $displayName 128 'root.displayName'

        $contentEl = [System.Text.Json.JsonElement]::new()
        if (-not $root.TryGetProperty('content', [ref]$contentEl) -or $contentEl.ValueKind -ne [System.Text.Json.JsonValueKind]::Object) {
            Fail "Missing or non-object 'content' field."
        }
        Assert-UniqueKeys $contentEl 'content'

        $contentBytes = [System.Text.Encoding]::UTF8.GetByteCount($contentEl.GetRawText())
        if ($contentBytes -gt 32768) {
            Fail "Serialized 'content' exceeds 32768 bytes (actual: $contentBytes)."
        }

        Assert-AllowedKeys $contentEl @('segments', 'gap', 'maxWidth', 'blinkPeriodMs') 'content'

        $gapEl = [System.Text.Json.JsonElement]::new()
        if ($contentEl.TryGetProperty('gap', [ref]$gapEl)) {
            if ($gapEl.ValueKind -ne [System.Text.Json.JsonValueKind]::Number) { Fail "content.gap must be a number." }
            $gap = $gapEl.GetDouble()
            if ([double]::IsNaN($gap) -or [double]::IsInfinity($gap) -or $gap -lt 0 -or $gap -gt 24) {
                Fail "content.gap must be between 0 and 24 (actual: $gap)."
            }
        }

        $maxWidthEl = [System.Text.Json.JsonElement]::new()
        if ($contentEl.TryGetProperty('maxWidth', [ref]$maxWidthEl)) {
            $mw = 0
            if ($maxWidthEl.ValueKind -ne [System.Text.Json.JsonValueKind]::Number -or -not $maxWidthEl.TryGetInt32([ref]$mw)) {
                Fail "content.maxWidth must be an integer."
            }
            if ($mw -lt 80 -or $mw -gt 1200) {
                Fail "content.maxWidth must be between 80 and 1200 (actual: $mw)."
            }
        }

        $blinkEl = [System.Text.Json.JsonElement]::new()
        if ($contentEl.TryGetProperty('blinkPeriodMs', [ref]$blinkEl)) {
            $bp = 0
            if ($blinkEl.ValueKind -ne [System.Text.Json.JsonValueKind]::Number -or -not $blinkEl.TryGetInt32([ref]$bp)) {
                Fail "content.blinkPeriodMs must be an integer."
            }
            if ($bp -lt 350 -or $bp -gt 2000) {
                Fail "content.blinkPeriodMs must be between 350 and 2000 (actual: $bp)."
            }
        }

        $segsEl = [System.Text.Json.JsonElement]::new()
        if (-not $contentEl.TryGetProperty('segments', [ref]$segsEl) -or $segsEl.ValueKind -ne [System.Text.Json.JsonValueKind]::Array) {
            Fail "Missing or non-array 'content.segments' field."
        }
        $segCount = $segsEl.GetArrayLength()
        if ($segCount -lt 1 -or $segCount -gt 16) {
            Fail "content.segments must contain 1 to 16 items (actual: $segCount)."
        }

        $segIds = [System.Collections.Generic.HashSet[string]]::new([System.StringComparer]::Ordinal)
        $validSemantics = [System.Collections.Generic.HashSet[string]]::new([System.StringComparer]::Ordinal)
        foreach ($s in @('positive', 'busy', 'attention', 'inactive')) { [void]$validSemantics.Add($s) }

        $segIndex = 0
        foreach ($seg in $segsEl.EnumerateArray()) {
            if ($seg.ValueKind -ne [System.Text.Json.JsonValueKind]::Object) {
                Fail "content.segments[$segIndex] must be an object."
            }
            Assert-UniqueKeys $seg "content.segments[$segIndex]"
            Assert-AllowedKeys $seg @('id', 'runs', 'indicator') "content.segments[$segIndex]"

            $segIdEl = [System.Text.Json.JsonElement]::new()
            if (-not $seg.TryGetProperty('id', [ref]$segIdEl) -or $segIdEl.ValueKind -ne [System.Text.Json.JsonValueKind]::String) {
                Fail "content.segments[$segIndex].id must be a string."
            }
            $segId = $segIdEl.GetString()
            Assert-ValidId $segId "content.segments[$segIndex].id"
            if (-not $segIds.Add($segId)) {
                Fail "Duplicate segment id '$segId'."
            }

            $runsEl = [System.Text.Json.JsonElement]::new()
            if (-not $seg.TryGetProperty('runs', [ref]$runsEl) -or $runsEl.ValueKind -ne [System.Text.Json.JsonValueKind]::Array) {
                Fail "content.segments[$segIndex].runs must be an array."
            }
            $runCount = $runsEl.GetArrayLength()
            if ($runCount -lt 1 -or $runCount -gt 8) {
                Fail "content.segments[$segIndex].runs must contain 1 to 8 items (actual: $runCount)."
            }
            $runIndex = 0
            foreach ($run in $runsEl.EnumerateArray()) {
                if ($run.ValueKind -ne [System.Text.Json.JsonValueKind]::Object) {
                    Fail "content.segments[$segIndex].runs[$runIndex] must be an object."
                }
                Assert-UniqueKeys $run "content.segments[$segIndex].runs[$runIndex]"
                Assert-AllowedKeys $run @('text', 'bold') "content.segments[$segIndex].runs[$runIndex]"

                $textEl = [System.Text.Json.JsonElement]::new()
                if (-not $run.TryGetProperty('text', [ref]$textEl) -or $textEl.ValueKind -ne [System.Text.Json.JsonValueKind]::String) {
                    Fail "content.segments[$segIndex].runs[$runIndex].text must be a string."
                }
                Assert-NoControlChars $textEl.GetString() 256 "content.segments[$segIndex].runs[$runIndex].text"

                $boldEl = [System.Text.Json.JsonElement]::new()
                if ($run.TryGetProperty('bold', [ref]$boldEl)) {
                    if ($boldEl.ValueKind -ne [System.Text.Json.JsonValueKind]::True -and $boldEl.ValueKind -ne [System.Text.Json.JsonValueKind]::False) {
                        Fail "content.segments[$segIndex].runs[$runIndex].bold must be a boolean."
                    }
                }
                $runIndex++
            }

            $indEl = [System.Text.Json.JsonElement]::new()
            if ($seg.TryGetProperty('indicator', [ref]$indEl)) {
                if ($indEl.ValueKind -ne [System.Text.Json.JsonValueKind]::Object) {
                    Fail "content.segments[$segIndex].indicator must be an object (null is disallowed in static .magicplugin)."
                }
                Assert-UniqueKeys $indEl "content.segments[$segIndex].indicator"
                Assert-AllowedKeys $indEl @('semantic', 'size') "content.segments[$segIndex].indicator"

                $semEl = [System.Text.Json.JsonElement]::new()
                if (-not $indEl.TryGetProperty('semantic', [ref]$semEl) -or $semEl.ValueKind -ne [System.Text.Json.JsonValueKind]::String) {
                    Fail "content.segments[$segIndex].indicator.semantic must be a string."
                }
                $sem = $semEl.GetString()
                if (-not $validSemantics.Contains($sem)) {
                    Fail "content.segments[$segIndex].indicator.semantic must be one of positive/busy/attention/inactive (actual: '$sem')."
                }

                $sizeEl = [System.Text.Json.JsonElement]::new()
                if ($indEl.TryGetProperty('size', [ref]$sizeEl)) {
                    $sz = 0
                    if ($sizeEl.ValueKind -ne [System.Text.Json.JsonValueKind]::Number -or -not $sizeEl.TryGetInt32([ref]$sz)) {
                        Fail "content.segments[$segIndex].indicator.size must be an integer."
                    }
                    if ($sz -lt 3 -or $sz -gt 12) {
                        Fail "content.segments[$segIndex].indicator.size must be between 3 and 12 (actual: $sz)."
                    }
                }
            }
            $segIndex++
        }

        Write-Output 'VALIDATE_OK'
        exit 0
    }

    Fail "Unsupported protocol '$protocol'. Expected 'Magic.ToolbarExtension/1' or 'Magic.CardPlugin/1'."
} finally {
    $doc.Dispose()
}
