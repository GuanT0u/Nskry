# Run in an elevated PowerShell 7 session on an unlocked Windows desktop.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Executable,
    [Parameter(Mandatory)][string]$BuildCommit,
    [Parameter(Mandatory)][string]$OutputDirectory,
    [string[]]$PluginDirectories = @(),
    [switch]$Short
)

$ErrorActionPreference = 'Stop'
$exe = (Resolve-Path -LiteralPath $Executable).Path
$out = [IO.Path]::GetFullPath($OutputDirectory)
if (Test-Path -LiteralPath $out) { throw 'Use a new output directory.' }
if (Get-Process Nskry,Nskry.Settings -ErrorAction SilentlyContinue |
    Where-Object SessionId -eq ([Diagnostics.Process]::GetCurrentProcess().SessionId)) {
    throw 'Exit the active Nskry instance before tracing.'
}
[void](New-Item -ItemType Directory -Path $out)
$status = wpr -status 2>&1 | Out-String
$status | Set-Content -LiteralPath (Join-Path $out 'status-before.txt')
if ($LASTEXITCODE -ne 0 -or $status -notmatch 'WPR is not recording') {
    throw 'Could not confirm that Windows Performance Recorder is idle.'
}
$profiles = if ($Short) { '-start', 'CPU.Light', '-start', 'DesktopComposition.Light' }
else { '-start', 'CPU', '-start', 'GPU', '-start', 'DesktopComposition' }
wpr @profiles -filemode *> (Join-Path $out 'start.log')
if ($LASTEXITCODE -ne 0) { throw "WPR could not start. See $out/start.log." }
try {
    $workload = if ($Short) { @{} } else { @{ LongSessionSeconds = 120; LongSessionWorkload = 'Mixed'; GpuCounters = $true } }
    & (Join-Path $PSScriptRoot 'measure_settings_resources.ps1') -Executable $exe -BuildCommit $BuildCommit `
        -PluginDirectories $PluginDirectories -OutputDirectory (Join-Path $out 'workload') `
        -FixtureOpenCommand -BatchOrder WinUI -FourPageLoops 0 -RoundsPerBatch 1 `
        -BaselineSeconds 5 -CloseSampleSeconds 5 @workload
} finally {
    wpr -stop (Join-Path $out 'settings.etl') *> (Join-Path $out 'stop.log')
    if ($LASTEXITCODE -ne 0) { Write-Warning "WPR could not save the trace. See $out/stop.log." }
}
$trace = Get-Item -LiteralPath (Join-Path $out 'settings.etl')
if ($trace.Length -eq 0) { throw 'WPR returned an empty trace.' }
if (Select-String -LiteralPath (Join-Path $out 'stop.log') -Pattern 'dropped [1-9][0-9]* events' -Quiet) {
    throw "WPR reported dropped events. See $out/stop.log."
}
$trace.FullName
