# Prepare a Segment Heap comparison from the exact same compiled Settings EXE.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$SourceDirectory,
    [Parameter(Mandatory)][string]$OutputDirectory,
    [Parameter(Mandatory)][string]$ManifestTool
)

$ErrorActionPreference = 'Stop'
$source = (Resolve-Path -LiteralPath $SourceDirectory).Path
$mt = (Resolve-Path -LiteralPath $ManifestTool).Path
$out = [IO.Path]::GetFullPath($OutputDirectory)
if (Test-Path -LiteralPath $out) { throw 'Use a new output directory.' }
Copy-Item -LiteralPath $source -Destination $out -Recurse
$settings = Join-Path $out 'settings-poc/Nscry.Settings.exe'
$manifest = Join-Path $out 'settings-segment.manifest'
& $mt -nologo "-inputresource:$settings;#1" "-out:$manifest"
if ($LASTEXITCODE -ne 0) { throw 'Could not extract the compiled manifest.' }
[xml]$xml = Get-Content -Raw -LiteralPath $manifest
if ($xml.SelectSingleNode("//*[local-name()='heapType']")) { throw 'Expected a default-heap source.' }
$windowsSettings = $xml.SelectSingleNode("//*[local-name()='windowsSettings']")
if (!$windowsSettings) { throw 'The Settings manifest has no windowsSettings element.' }
$heap = $xml.CreateElement('heapType', 'http://schemas.microsoft.com/SMI/2020/WindowsSettings')
$heap.InnerText = 'SegmentHeap'
[void]$windowsSettings.AppendChild($heap)
$xml.Save($manifest)
& $mt -nologo "-manifest" $manifest "-outputresource:$settings;#1"
if ($LASTEXITCODE -ne 0) { throw 'Could not write the Segment Heap manifest.' }
$embedded = Join-Path $out 'settings-segment-embedded.manifest'
& $mt -nologo "-inputresource:$settings;#1" "-out:$embedded"
if ($LASTEXITCODE -ne 0) { throw 'Could not read the rewritten embedded manifest.' }
[xml]$verified = Get-Content -Raw -LiteralPath $embedded
$declared = $verified.SelectSingleNode("//*[local-name()='heapType' and namespace-uri()='http://schemas.microsoft.com/SMI/2020/WindowsSettings']")
if ($declared.InnerText -ne 'SegmentHeap') { throw 'Segment Heap declaration did not round-trip.' }

function Get-SectionHashes([string]$Path) {
    $bytes = [IO.File]::ReadAllBytes($Path)
    $pe = [BitConverter]::ToInt32($bytes, 60)
    $count = [BitConverter]::ToUInt16($bytes, $pe + 6)
    $table = $pe + 24 + [BitConverter]::ToUInt16($bytes, $pe + 20)
    $hashes = [ordered]@{}
    for ($i = 0; $i -lt $count; $i++) {
        $section = $table + 40 * $i
        $name = [Text.Encoding]::ASCII.GetString($bytes, $section, 8).TrimEnd([char]0)
        $size = [BitConverter]::ToInt32($bytes, $section + 16)
        $offset = [BitConverter]::ToInt32($bytes, $section + 20)
        $data = [byte[]]::new($size)
        [Array]::Copy($bytes, $offset, $data, 0, $size)
        $hashes[$name] = [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($data))
    }
    return $hashes
}

$original = Join-Path $source 'settings-poc/Nscry.Settings.exe'
$before = Get-SectionHashes $original
$after = Get-SectionHashes $settings
$sectionNames = @(@($before.Keys) + @($after.Keys) | Sort-Object -Unique)
$changed = @($sectionNames | Where-Object { $before[$_] -ne $after[$_] })
if ($changed.Count -ne 1 -or $changed[0] -ne '.rsrc' -or !$before['.text']) {
    throw "Expected only the resource section to change; observed: $($changed -join ', ')."
}
[ordered]@{
    Original = Get-FileHash -LiteralPath $original
    Segment = Get-FileHash -LiteralPath $settings
    Core = Get-FileHash -LiteralPath (Join-Path $out 'Nscry.exe')
    OriginalSections = $before
    SegmentSections = $after
} | ConvertTo-Json -Depth 3 | Set-Content -LiteralPath (Join-Path $out 'heap-fixture.json') -Encoding utf8
