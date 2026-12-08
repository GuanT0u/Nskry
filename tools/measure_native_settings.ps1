# Measures the Win32 Settings window with a disposable LOCALAPPDATA.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Executable,
    [Parameter(Mandatory)][string]$OutputDirectory,
    [ValidateRange(0, 3600)][int]$IdleSeconds = 600,
    [ValidateRange(0, 500)][int]$OpenCount = 30
)

$ErrorActionPreference = 'Stop'
$exe = (Resolve-Path -LiteralPath $Executable).Path
$output = (New-Item -ItemType Directory -Path $OutputDirectory -Force).FullName
if (Get-Process -Name Nscry -ErrorAction SilentlyContinue) {
    throw 'Nscry is already running in this session. Close it before collecting a separate baseline.'
}

Add-Type @'
using System;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;

public static class NativeSettingsProbe {
    [ComImport, Guid("618736E0-3C3D-11CF-810C-00AA00389B71"), InterfaceType(ComInterfaceType.InterfaceIsIDispatch)]
    interface MenuAccessible {
        [DispId(-5001)] int ChildCount { get; }
        [DispId(-5003), IndexerName("accName")] string this[[MarshalAs(UnmanagedType.Struct)] object child] { get; }
        [DispId(-5018)] void Invoke([MarshalAs(UnmanagedType.Struct)] object child);
    }

    [DllImport("oleacc.dll")] static extern int AccessibleObjectFromWindow(
        IntPtr hwnd, uint objectId, in Guid iid, [MarshalAs(UnmanagedType.Interface)] out MenuAccessible accessible);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    static extern IntPtr FindWindowEx(IntPtr parent, IntPtr after, string type, string caption);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr hwnd, out uint pid);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr hwnd);
    [DllImport("user32.dll")] public static extern bool IsWindowEnabled(IntPtr hwnd);
    [DllImport("user32.dll")] public static extern IntPtr GetDlgItem(IntPtr hwnd, int id);
    [DllImport("user32.dll")] static extern uint GetGuiResources(IntPtr process, uint flags);
    [DllImport("kernel32.dll")] static extern IntPtr OpenProcess(uint access, bool inherit, uint processId);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr handle);


    [DllImport("kernel32.dll")] static extern bool K32GetProcessMemoryInfo(
        IntPtr process, ref ExtendedMemory counters, uint size);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr hwnd, uint msg, IntPtr wp, IntPtr lp);
    [DllImport("user32.dll")] static extern IntPtr SendMessageTimeout(
        IntPtr hwnd, uint msg, IntPtr wp, IntPtr lp, uint flags, uint timeout, out UIntPtr result);

    public static bool CanDispatch(IntPtr hwnd) {
        UIntPtr result;
        return SendMessageTimeout(hwnd, 0, IntPtr.Zero, IntPtr.Zero, 3, 100, out result) != IntPtr.Zero;
    }

    public static uint GuiResources(uint pid, uint flags) {
        var process = OpenProcess(0x400, false, pid);
        if (process == IntPtr.Zero) return 0;
        try { return GetGuiResources(process, flags); }
        finally { CloseHandle(process); }
    }

    [StructLayout(LayoutKind.Sequential)]
    struct ExtendedMemory {
        public uint Size, PageFaults;
        public UIntPtr PeakWorkingSet, WorkingSet, PeakPagedPool, PagedPool, PeakNonPagedPool,
            NonPagedPool, Pagefile, PeakPagefile, PrivateUsage, PrivateWorkingSet;
        public ulong SharedCommit;
    }

    public static ulong? PrivateWorkingSet(uint pid) {
        var process = OpenProcess(0x410, false, pid);
        if (process == IntPtr.Zero) return null;
        try {
            var counters = new ExtendedMemory { Size = (uint)Marshal.SizeOf<ExtendedMemory>() };
            return K32GetProcessMemoryInfo(process, ref counters, counters.Size)
                ? counters.PrivateWorkingSet.ToUInt64() : (ulong?)null;
        } finally { CloseHandle(process); }
    }

    public static bool InvokeSettings(IntPtr hwnd) {
        var iid = typeof(MenuAccessible).GUID;
        foreach (var objectId in new uint[] { 0xFFFFFFFC, 0xFFFFFFFD }) {
            MenuAccessible menu;
            if (AccessibleObjectFromWindow(hwnd, objectId, in iid, out menu) != 0 || menu == null) continue;
            try {
                for (int i = 1; i <= menu.ChildCount; ++i) {
                    var name = menu[i];
                    if (name == null || !name.StartsWith("Settings", StringComparison.Ordinal)) continue;
                    menu.Invoke(i);
                    return true;
                }
            } finally { Marshal.ReleaseComObject(menu); }
        }
        return false;
    }

    public static IntPtr Find(uint pid, bool messageOnly, string type, string caption) {
        if (string.IsNullOrEmpty(type)) type = null;
        if (string.IsNullOrEmpty(caption)) caption = null;
        IntPtr parent = messageOnly ? new IntPtr(-3) : IntPtr.Zero;
        IntPtr hwnd = IntPtr.Zero;
        while ((hwnd = FindWindowEx(parent, hwnd, type, caption)) != IntPtr.Zero) {
            uint owner;
            GetWindowThreadProcessId(hwnd, out owner);
            if (owner == pid) return hwnd;
        }
        return IntPtr.Zero;
    }
}
'@

function Wait-For([scriptblock]$Read, [string]$Description, [int]$Milliseconds = 5000) {
    $timeout = [Diagnostics.Stopwatch]::StartNew()
    while ($timeout.ElapsedMilliseconds -lt $Milliseconds) {
        $value = & $Read
        if ($value -is [IntPtr]) {
            if ($value -ne [IntPtr]::Zero) { return $value }
        } elseif ($value) {
            return $value
        }
        Start-Sleep -Milliseconds 2
    }
    throw "Timed out waiting for $Description."
}

function Measure-Process($Process) {
    $Process.Refresh()
    return [ordered]@{
        CpuMs = $Process.TotalProcessorTime.TotalMilliseconds
        PrivateBytes = $Process.PrivateMemorySize64
        WorkingSet = $Process.WorkingSet64
        PrivateWorkingSet = [NativeSettingsProbe]::PrivateWorkingSet($Process.Id)
        Threads = $Process.Threads.Count
        Handles = $Process.HandleCount
        Gdi = [NativeSettingsProbe]::GuiResources($Process.Id, 0)
        User = [NativeSettingsProbe]::GuiResources($Process.Id, 1)
    }
}

function Open-TrayMenu($CoreProcess, [IntPtr]$MainWindow) {
    $anchor = (150 -shl 16) -bor 150
    foreach ($attempt in 1..3) {
        if (![NativeSettingsProbe]::PostMessage($MainWindow, 0x401, [IntPtr]$anchor, [IntPtr]0x7b)) {
            throw 'Could not send the tray menu command.'
        }
        try {
            $menu = Wait-For {
                $w = [NativeSettingsProbe]::Find($CoreProcess.Id, $false, '#32768', $null)
                if ($w -ne [IntPtr]::Zero -and [NativeSettingsProbe]::IsWindowVisible($w)) { $w }
            } 'tray menu' 1000
            return [pscustomobject]@{ Window = $menu; Attempt = $attempt }
        } catch {
            if ($attempt -eq 3 -or $CoreProcess.HasExited) { throw }
        }
    }
}

$profilePath = Join-Path $output ("profile-" + [guid]::NewGuid().ToString('N'))
$config = New-Item -ItemType Directory -Path (Join-Path $profilePath 'Nskry/config') -Force
'{"general":{"show_startup_hint":false,"notifications":false,"language":"en"},"hotkeys":{"core.capture":"","core.exit":"","core.monitor":""}}' |
    Set-Content -LiteralPath (Join-Path $config.FullName 'settings.json') -Encoding utf8NoBOM
$start = [Diagnostics.ProcessStartInfo]::new($exe)
$start.UseShellExecute = $false
$start.Environment['LOCALAPPDATA'] = $profilePath
$idle = [System.Collections.Generic.List[object]]::new()
$opening = [System.Collections.Generic.List[object]]::new()
$core = $null
$main = [IntPtr]::Zero
try {
    $core = [Diagnostics.Process]::Start($start)
    $main = Wait-For { [NativeSettingsProbe]::Find($core.Id, $true, 'NskryMain', $null) } 'Nscry message window'
    if ($IdleSeconds) {
        Start-Sleep -Seconds 2
        $timer = [Diagnostics.Stopwatch]::StartNew()
        for ($second = 0; $second -le $IdleSeconds; $second += 5) {
            $delay = $second * 1000 - $timer.ElapsedMilliseconds
            if ($delay -gt 0) { Start-Sleep -Milliseconds $delay }
            $sample = Measure-Process $core
            $sample.ElapsedMs = $timer.ElapsedMilliseconds
            $idle.Add($sample)
        }
    }
    for ($index = 1; $index -le $OpenCount; ++$index) {
        $before = Measure-Process $core
        $menu = Open-TrayMenu $core $main
        $timer = [Diagnostics.Stopwatch]::StartNew()
        if (![NativeSettingsProbe]::InvokeSettings($menu.Window)) { throw 'The tray menu did not expose the Settings entry.' }
        $window = Wait-For {
            $w = [NativeSettingsProbe]::Find($core.Id, $false, 'NskrySettings', $null)
            if ($w -ne [IntPtr]::Zero -and [NativeSettingsProbe]::IsWindowVisible($w) -and
                [NativeSettingsProbe]::IsWindowEnabled($w) -and [NativeSettingsProbe]::CanDispatch($w) -and
                [NativeSettingsProbe]::GetDlgItem($w, 100) -ne [IntPtr]::Zero) { $w }
        } 'visible, configured Settings'
        $readyMs = $timer.Elapsed.TotalMilliseconds
        $sample = Measure-Process $core
        $sample.Sample = $index
        $sample.TrayAttempt = $menu.Attempt
        $sample.ReadyMs = $readyMs
        $sample.CoreBeforePrivateBytes = $before.PrivateBytes
        $closeTimer = [Diagnostics.Stopwatch]::StartNew()
        [void][NativeSettingsProbe]::PostMessage($window, 0x10, [IntPtr]::Zero, [IntPtr]::Zero)
        [void](Wait-For { [NativeSettingsProbe]::Find($core.Id, $false, 'NskrySettings', $null) -eq [IntPtr]::Zero } 'Settings to close')
        $sample.CloseMs = $closeTimer.Elapsed.TotalMilliseconds
        Start-Sleep -Milliseconds 100
        $sample.CoreAfterPrivateBytes = (Measure-Process $core).PrivateBytes
        $opening.Add($sample)
    }
} finally {
    if ($core -and !$core.HasExited) {
        if ($main -ne [IntPtr]::Zero) { [void][NativeSettingsProbe]::PostMessage($main, 0x10, [IntPtr]::Zero, [IntPtr]::Zero) }
        if (!$core.WaitForExit(3000)) { $core.Kill(); $core.WaitForExit() }
    }
    if ($core) { $core.Dispose() }
    ConvertTo-Json -InputObject @($idle.ToArray()) | Set-Content -LiteralPath (Join-Path $output 'idle.json')
    ConvertTo-Json -InputObject @($opening.ToArray()) | Set-Content -LiteralPath (Join-Path $output 'settings.json')
}
