# Observe the client area on an unlocked desktop. Stores only grid hashes, never images.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Executable,
    [Parameter(Mandatory)][string]$OutputDirectory,
    [ValidateRange(1, 30)][int]$Pairs = 10
)

$ErrorActionPreference = 'Stop'
if (Get-Process Nscry,Nscry.Settings -ErrorAction SilentlyContinue) { throw 'Exit Nscry before measuring.' }
$exe = (Resolve-Path -LiteralPath $Executable).Path
$companion = Join-Path (Split-Path $exe) 'settings-poc/Nscry.Settings.exe'
$out = [IO.Path]::GetFullPath($OutputDirectory)
if (Test-Path -LiteralPath $out) { throw 'Use a new output directory.' }
Add-Type -Path (Join-Path $PSScriptRoot 'settings_resource_probe.cs')
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class SettingsVisibleProbe {
    [StructLayout(LayoutKind.Sequential)]
    struct Rect { public int Left, Top, Right, Bottom; }
    [StructLayout(LayoutKind.Sequential)]
    struct Point { public int X, Y; }
    [DllImport("user32.dll")] static extern bool GetClientRect(IntPtr window, out Rect area);
    [DllImport("user32.dll")] static extern bool ClientToScreen(IntPtr window, ref Point point);
    [DllImport("user32.dll")] static extern IntPtr GetDC(IntPtr window);
    [DllImport("user32.dll")] static extern int ReleaseDC(IntPtr window, IntPtr dc);
    [DllImport("user32.dll")] static extern IntPtr WindowFromPoint(Point point);
    [DllImport("user32.dll")] static extern bool IsChild(IntPtr parent, IntPtr child);
    [DllImport("gdi32.dll")] static extern IntPtr CreateCompatibleDC(IntPtr dc);
    [DllImport("gdi32.dll")] static extern IntPtr CreateCompatibleBitmap(IntPtr dc, int width, int height);
    [DllImport("gdi32.dll")] static extern IntPtr SelectObject(IntPtr dc, IntPtr obj);
    [DllImport("gdi32.dll")] static extern bool DeleteObject(IntPtr obj);
    [DllImport("gdi32.dll")] static extern bool DeleteDC(IntPtr dc);
    [DllImport("gdi32.dll")] static extern bool StretchBlt(IntPtr dest, int x, int y, int width, int height,
        IntPtr source, int sourceX, int sourceY, int sourceWidth, int sourceHeight, uint operation);
    [DllImport("gdi32.dll")] static extern uint GetPixel(IntPtr dc, int x, int y);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr window, out uint pid);
    [DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr awareness);

    public static ulong ClientSignature(IntPtr window) {
        if (!GetClientRect(window, out Rect area) || area.Right < 200 || area.Bottom < 160) return 0;
        Point origin = default;
        if (!ClientToScreen(window, ref origin)) return 0;
        for (int row = 1; row <= 3; ++row) {
            for (int col = 1; col <= 3; ++col) {
                var point = new Point { X = origin.X + area.Right * col / 4, Y = origin.Y + area.Bottom * row / 4 };
                var top = WindowFromPoint(point);
                if (top != window && !IsChild(window, top)) return 0;
            }
        }
        IntPtr dc = GetDC(IntPtr.Zero);
        if (dc == IntPtr.Zero) return 0;
        IntPtr sample = IntPtr.Zero, bitmap = IntPtr.Zero, previous = IntPtr.Zero;
        try {
            sample = CreateCompatibleDC(dc);
            bitmap = CreateCompatibleBitmap(dc, 65, 45);
            if (sample == IntPtr.Zero || bitmap == IntPtr.Zero) return 0;
            previous = SelectObject(sample, bitmap);
            if (previous == IntPtr.Zero || !StretchBlt(sample, 0, 0, 65, 45, dc,
                origin.X, origin.Y, area.Right, area.Bottom, 0x00CC0020)) return 0;
            ulong hash = 14695981039346656037UL;
            uint first = 0;
            bool different = false;
            for (int row = 1; row <= 9; ++row) {
                for (int col = 1; col <= 13; ++col) {
                    var pixel = GetPixel(sample, col * 4, row * 4);
                    if (pixel == uint.MaxValue) return 0;
                    pixel &= 0x00F8F8F8;
                    if (row == 1 && col == 1) first = pixel;
                    different |= pixel != first;
                    hash = unchecked((hash ^ pixel) * 1099511628211UL);
                }
            }
            return different ? hash : 0;
        } finally {
            if (previous != IntPtr.Zero) SelectObject(sample, previous);
            if (bitmap != IntPtr.Zero) DeleteObject(bitmap);
            if (sample != IntPtr.Zero) DeleteDC(sample);
            ReleaseDC(IntPtr.Zero, dc);
        }
    }
}
'@

$config = New-Item -ItemType Directory -Path (Join-Path $out 'profile/Nskry/config') -Force
'{"general":{"run_at_startup":false,"notifications":false,"show_startup_hint":false,"language":"en","theme":"light"},"hotkeys":{"core.capture":"","core.exit":"","core.monitor":""}}' |
    Set-Content -LiteralPath (Join-Path $config.FullName 'settings.json') -Encoding utf8
Get-FileHash -LiteralPath $exe,$companion | Export-Csv (Join-Path $out 'hashes.csv') -NoTypeInformation
$dpi = [SettingsVisibleProbe]::SetThreadDpiAwarenessContext([IntPtr](-4))
if ($dpi -eq [IntPtr]::Zero) { throw 'Physical desktop coordinates are unavailable.' }
try {
    for ($pair = 1; $pair -le $Pairs; ++$pair) {
        $order = if ($pair % 2) { 'Win32', 'WinUI' } else { 'WinUI', 'Win32' }
        foreach ($mode in $order) {
            $start = [Diagnostics.ProcessStartInfo]::new($exe)
            $start.Environment['LOCALAPPDATA'] = Join-Path $out 'profile'
            if ($mode -eq 'WinUI') { $start.ArgumentList.Add('--settings-poc') }
            $core = [Diagnostics.Process]::Start($start)
            $main = [IntPtr]::Zero
            $window = [IntPtr]::Zero
            try {
                $wait = [Diagnostics.Stopwatch]::StartNew()
                while ($main -eq [IntPtr]::Zero -and !$core.HasExited -and $wait.ElapsedMilliseconds -lt 5000) {
                    $main = [SettingsResourceProbe]::FindWindow($core.Id, $true, 'NskryMain', $null)
                    if ($main -eq [IntPtr]::Zero) { Start-Sleep -Milliseconds 20 }
                }
                if ($main -eq [IntPtr]::Zero) { throw 'Core did not start.' }
                Start-Sleep -Milliseconds 500
                $clock = [Diagnostics.Stopwatch]::StartNew()
                if (![SettingsResourceProbe]::PostMessage($main, 0x86f0, [IntPtr]0x4e534b, [IntPtr]::Zero)) { throw 'Could not open the fixture.' }
                $samples = [Collections.Generic.List[object]]::new()
                $firstVisible = $null
                $ready = $null
                while ($clock.ElapsedMilliseconds -lt 2400) {
                    if ($window -eq [IntPtr]::Zero) {
                        if ($mode -eq 'Win32') {
                            $window = [SettingsResourceProbe]::FindWindow($core.Id, $false, 'NskrySettings', $null)
                        } else {
                            $foreground = [SettingsResourceProbe]::GetForegroundWindow()
                            [uint32]$owner = 0
                            [void][SettingsVisibleProbe]::GetWindowThreadProcessId($foreground, [ref]$owner)
                            if ([SettingsResourceProbe]::Descendants($core.Id, [SettingsResourceProbe]::Snapshot()) |
                                Where-Object { $_.Pid -eq $owner -and $_.Name -eq 'Nscry.Settings.exe' }) {
                                $window = $foreground
                            }
                        }
                        if ($window -ne [IntPtr]::Zero) { $firstVisible = $clock.Elapsed.TotalMilliseconds }
                    }
                    if ($window -ne [IntPtr]::Zero) {
                        if ($mode -eq 'WinUI' -and $null -eq $ready -and
                            [SettingsResourceProbe]::FindWindow($owner, $false, $null, 'Nscry Settings (Preview)') -eq $window) {
                            $ready = $clock.Elapsed.TotalMilliseconds
                        }
                        $signature = [SettingsVisibleProbe]::ClientSignature($window)
                        $samples.Add([pscustomobject]@{ Pair = $pair; Mode = $mode; Ms = [math]::Round($clock.Elapsed.TotalMilliseconds, 2); Signature = $signature })
                    }
                    Start-Sleep -Milliseconds 10
                }
                $samples | Export-Csv (Join-Path $out 'samples.csv') -Append -NoTypeInformation
                $reference = @($samples | Select-Object -Last 3)
                if ($reference.Count -ne 3 -or !$reference[0].Signature -or
                    @($reference.Signature | Select-Object -Unique).Count -ne 1) {
                    throw "Client area did not settle in pair $pair ($mode). Check desktop foreground and occlusion."
                }
                $firstContent = $samples | Where-Object Signature -ne 0 | Select-Object -First 1
                $settled = $samples.Count - 1
                while ($settled -gt 0 -and $samples[$settled - 1].Signature -eq $reference[0].Signature) { --$settled }
                [pscustomobject]@{ Pair = $pair; Mode = $mode; WindowMs = [math]::Round($firstVisible, 2)
                    ReadyTitleMs = if ($null -ne $ready) { [math]::Round($ready, 2) }
                    NonUniformClientMs = $firstContent.Ms; FinalClientSignatureMs = $samples[$settled].Ms } |
                    Export-Csv (Join-Path $out 'rounds.csv') -Append -NoTypeInformation
            } finally {
                if ($window -ne [IntPtr]::Zero) { [void][SettingsResourceProbe]::PostMessage($window, 0x10, [IntPtr]::Zero, [IntPtr]::Zero) }
                if ($main -ne [IntPtr]::Zero) { [void][SettingsResourceProbe]::PostMessage($main, 0x10, [IntPtr]::Zero, [IntPtr]::Zero) }
                if (!$core.WaitForExit(5000)) { $core.Kill(); $core.WaitForExit() }
                $core.Dispose()
            }
        }
    }
} finally { [void][SettingsVisibleProbe]::SetThreadDpiAwarenessContext($dpi) }
