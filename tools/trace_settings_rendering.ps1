# Run in an elevated PowerShell 7 session on an unlocked Windows desktop.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Executable,
    [Parameter(Mandatory)][string]$BuildCommit,
    [Parameter(Mandatory)][string]$OutputDirectory,
    [string[]]$PluginDirectories = @(),
    [switch]$Short,
    [string]$FrameProbe,
    [ValidateRange(15, 3600)][int]$IdleSeconds,
    [ValidateSet('Focused', 'Unfocused', 'Minimized')][string]$IdleState = 'Focused',
    [switch]$IdlePower,
    [switch]$IdleEnergyOnly,
    [switch]$IdleAfterClose,
    [switch]$IdleSettingsFirst
)

$ErrorActionPreference = 'Stop'
$exe = (Resolve-Path -LiteralPath $Executable).Path
$out = [IO.Path]::GetFullPath($OutputDirectory)
if (($IdlePower -or $IdleEnergyOnly -or $IdleAfterClose) -and !$IdleSeconds) {
    throw 'Power profiling and the final Core-only window require an idle comparison.'
}
if ($IdleEnergyOnly -and $IdlePower) { throw 'Choose one of -IdlePower and -IdleEnergyOnly.' }
if ($IdleSettingsFirst -and !$IdleAfterClose) { throw '-IdleSettingsFirst requires -IdleAfterClose.' }
if ($Short -and $IdleSeconds) { throw 'Choose either -Short or an idle comparison.' }
if ($FrameProbe -and !$Short) { throw '-FrameProbe requires -Short.' }
if ($FrameProbe -and $PluginDirectories.Count) { throw 'The desktop frame probe uses its own empty fixture profile.' }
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
$profiles = if ($IdleEnergyOnly) { '-start', 'Power.Light' }
elseif ($IdleSeconds) {
    '-start', 'CPU.Light'
    if ($IdlePower) { '-start', 'Power.Light' }
}
elseif ($Short) { '-start', 'CPU.Light', '-start', 'DesktopComposition.Light' }
else { '-start', 'CPU', '-start', 'GPU', '-start', 'DesktopComposition' }
wpr @profiles -filemode *> (Join-Path $out 'start.log')
if ($LASTEXITCODE -ne 0) { throw "WPR could not start. See $out/start.log." }
try {
    $workload = if ($IdleSeconds) { @{
        BaselineSeconds = $IdleSeconds; LongSessionSeconds = $IdleSeconds
        LongSessionWorkload = 'Idle'; IdleComparisonState = $IdleState; IdleAfterClose = $IdleAfterClose
        IdleSettingsFirst = $IdleSettingsFirst
    } } elseif ($Short) { @{ BaselineSeconds = 5 } }
    else { @{ BaselineSeconds = 5; LongSessionSeconds = 120; LongSessionWorkload = 'Mixed'; GpuCounters = $true } }
    if ($FrameProbe) {
        & (Join-Path $PSScriptRoot 'measure_settings_desktop_frames.ps1') -Executable $exe `
            -FrameProbe $FrameProbe -OutputDirectory (Join-Path $out 'workload') -Rounds 1
    } else {
        & (Join-Path $PSScriptRoot 'measure_settings_resources.ps1') -Executable $exe -BuildCommit $BuildCommit `
            -PluginDirectories $PluginDirectories -OutputDirectory (Join-Path $out 'workload') `
            -FixtureOpenCommand -BatchOrder WinUI -FourPageLoops 0 -RoundsPerBatch 1 `
            -CloseSampleSeconds 5 @workload
    }
} finally {
    wpr -stop (Join-Path $out 'settings.etl') *> (Join-Path $out 'stop.log')
    if ($LASTEXITCODE -ne 0) { Write-Warning "WPR could not save the trace. See $out/stop.log." }
}
$trace = Get-Item -LiteralPath (Join-Path $out 'settings.etl')
if ($trace.Length -eq 0) { throw 'WPR returned an empty trace.' }
if (Select-String -LiteralPath (Join-Path $out 'stop.log') -Pattern 'dropped [1-9][0-9]* events' -Quiet) {
    throw "WPR reported dropped events. See $out/stop.log."
}
if ($IdleSeconds -or $FrameProbe) {
    $stats = Join-Path $out 'trace-stats.txt'
    xperf -i $trace.FullName -o $stats -a tracestats
    if ($LASTEXITCODE -ne 0 -or
        !(Select-String -LiteralPath $stats -Pattern 'Total # Lost Buffers\s*:\s*0\s*$' -Quiet) -or
        !(Select-String -LiteralPath $stats -Pattern 'Total # Lost Events\s*:\s*0\s*$' -Quiet)) {
        throw "Could not establish that the trace is lossless. See $stats."
    }
}
$trace.FullName
