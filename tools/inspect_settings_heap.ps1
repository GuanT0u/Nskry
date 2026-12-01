[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$TestHost,
    [Parameter(Mandatory)][string]$Settings,
    [Parameter(Mandatory)][string]$Debugger,
    [Parameter(Mandatory)][string]$OutputDirectory
)

$ErrorActionPreference = 'Stop'
$testExe = (Resolve-Path -LiteralPath $TestHost).Path
$settingsExe = (Resolve-Path -LiteralPath $Settings).Path
$cdb = (Resolve-Path -LiteralPath $Debugger).Path
$out = [IO.Path]::GetFullPath($OutputDirectory)
if (Test-Path -LiteralPath $out) { throw 'Use a new output directory.' }
$profile = Join-Path $out 'profile'
$config = New-Item -ItemType Directory (Join-Path $profile 'Nskry/config') -Force
Set-Content -LiteralPath (Join-Path $config.FullName 'settings.json') -Encoding utf8 -Value @'
{"general":{"run_at_startup":false,"show_startup_hint":false,"notifications":false},"hotkeys":{"core.capture":"","core.exit":"","core.monitor":""}}
'@
Add-Type -Path (Join-Path $PSScriptRoot 'settings_resource_probe.cs')
$cache = New-Item -ItemType Directory (Join-Path (Split-Path $out) 'debug-symbols') -Force
$start = [Diagnostics.ProcessStartInfo]::new($testExe)
$start.UseShellExecute = $false
foreach ($argument in '--preview-companion', $settingsExe, $profile) { $start.ArgumentList.Add($argument) }
$test = [Diagnostics.Process]::Start($start)
$window = [IntPtr]::Zero
try {
    $clock = [Diagnostics.Stopwatch]::StartNew()
    while ($window -eq [IntPtr]::Zero -and $clock.Elapsed.TotalSeconds -lt 15 -and !$test.HasExited) {
        foreach ($item in [SettingsResourceProbe]::Descendants($test.Id, [SettingsResourceProbe]::Snapshot())) {
            if ($item.Name -ne 'Nskry.Settings.exe') { continue }
            $window = [SettingsResourceProbe]::FindWindow($item.Pid, $false, $null, 'Nskry Settings (Preview)')
            if ($window -ne [IntPtr]::Zero) { $settingsPid = $item.Pid; break }
        }
        if ($window -eq [IntPtr]::Zero) { Start-Sleep -Milliseconds 100 }
    }
    if ($window -eq [IntPtr]::Zero) { throw 'The diagnostic Settings window did not become ready.' }
    Get-FileHash -LiteralPath $settingsExe, $cdb | Export-Csv -LiteralPath (Join-Path $out 'hashes.csv') -NoTypeInformation
    $command = '.symfix "{0}"; .reload /f ntdll.dll; dt ntdll!_PEB @$peb ProcessHeap; !heap; q' -f $cache.FullName
    $log = Join-Path $out 'heap.log'
    & $cdb -pv -p $settingsPid -c $command -logo $log
    if ($LASTEXITCODE -ne 0 -or !(Test-Path -LiteralPath $log)) { throw 'Debugger did not write a heap log.' }
} finally {
    if ($window -ne [IntPtr]::Zero) { [void][SettingsResourceProbe]::PostMessage($window, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) }
    if (!$test.WaitForExit(8000)) { $test.Kill(); $test.WaitForExit() }
    $test.Dispose()
}
