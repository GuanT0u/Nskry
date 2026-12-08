# Run on an unlocked desktop with the fixture Core and a built settings_desktop_frames probe.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Executable,
    [Parameter(Mandatory)][string]$FrameProbe,
    [Parameter(Mandatory)][string]$OutputDirectory,
    [ValidateRange(1,30)][int]$Rounds = 5
)

$ErrorActionPreference = 'Stop'
$fixture = (Resolve-Path -LiteralPath $Executable).Path
$probe = (Resolve-Path -LiteralPath $FrameProbe).Path
$out = [IO.Path]::GetFullPath($OutputDirectory)
if (Test-Path -LiteralPath $out) { throw 'Use a new output directory.' }
$session = [Diagnostics.Process]::GetCurrentProcess().SessionId
if (Get-Process Nscry,Nscry.Settings -ErrorAction SilentlyContinue | Where-Object SessionId -eq $session) {
    throw 'A Core instance is already running in this session.'
}
Add-Type -Path (Join-Path $PSScriptRoot 'settings_resource_probe.cs')
$profile = Join-Path $out 'profile'
$config = New-Item -ItemType Directory -Path (Join-Path $profile 'Nskry/config')
'{"general":{"show_startup_hint":false,"run_at_startup":false,"notifications":false,"language":"en","theme":"light"},"hotkeys":{"core.capture":"","core.exit":"","core.monitor":""}}' |
    Set-Content -LiteralPath (Join-Path $config.FullName 'settings.json')
Get-FileHash -LiteralPath $fixture,$probe,(Join-Path (Split-Path $fixture) 'settings-poc/Nscry.Settings.exe') |
    Export-Csv -LiteralPath (Join-Path $out 'hashes.csv') -NoTypeInformation
foreach ($round in 1..$Rounds) {
    $start = [Diagnostics.ProcessStartInfo]::new($fixture)
    $start.Environment['LOCALAPPDATA'] = $profile
    $start.ArgumentList.Add('--settings-poc')
    $core = [Diagnostics.Process]::Start($start)
    $main = [IntPtr]::Zero
    try {
        for ($attempt = 0; $attempt -lt 100 -and !$core.HasExited; ++$attempt) {
            $main = [SettingsResourceProbe]::FindWindow($core.Id, $true, 'NskryMain', $null)
            if ($main -ne [IntPtr]::Zero) { break }
            Start-Sleep -Milliseconds 40
        }
        if ($main -eq [IntPtr]::Zero) { throw 'Core did not start.' }
        Start-Sleep -Milliseconds 500
        & $probe $core.Id $main.ToInt64() > (Join-Path $out "frames-$round.csv") 2> (Join-Path $out "errors-$round.txt")
        if ($LASTEXITCODE -ne 0) { throw "Desktop probe failed in round $round with code $LASTEXITCODE." }
    } finally {
        if ($main -ne [IntPtr]::Zero) {
            [void][SettingsResourceProbe]::PostMessage($main, 0x10, [IntPtr]::Zero, [IntPtr]::Zero)
        }
        if (!$core.WaitForExit(5000)) { $core.Kill(); $core.WaitForExit() }
        $core.Dispose()
    }
}
