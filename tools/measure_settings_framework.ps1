# Use the existing lifecycle test host with the same pipe and closing protocol.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$TestHost,
    [Parameter(Mandatory)][string]$FrameworkProbe,
    [Parameter(Mandatory)][string]$Settings,
    [Parameter(Mandatory)][string]$OutputDirectory,
    [ValidateRange(1, 100)][int]$Samples = 10,
    [switch]$AtReady
)

$ErrorActionPreference = 'Stop'
$runner = (Resolve-Path $TestHost).Path
$probe = (Resolve-Path $FrameworkProbe).Path
$full = (Resolve-Path $Settings).Path
$output = (New-Item -ItemType Directory -Path $OutputDirectory).FullName
$profile = (New-Item -ItemType Directory -Path (Join-Path $output 'profile')).FullName
Get-FileHash $runner, $probe, $full | Export-Csv (Join-Path $output 'hashes.csv') -NoTypeInformation
$original = $env:NSKRY_FRAMEWORK_LAYER
try {
    for ($layer = 0; $layer -le 4; $layer++) {
        $env:NSKRY_FRAMEWORK_LAYER = "$layer"
        $exe = if ($layer -eq 4) { $full } else { $probe }
        $mode = if ($AtReady) { '--measure-companion' } else { '--measure-companion-stable' }
        & $runner $mode $exe $profile $Samples |
            Set-Content -LiteralPath (Join-Path $output "L$layer.csv") -Encoding utf8
        if ($LASTEXITCODE -ne 0) { throw "L$layer failed with exit code $LASTEXITCODE." }
    }
} finally {
    $env:NSKRY_FRAMEWORK_LAYER = $original
}
