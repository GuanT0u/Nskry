[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Executable,
    [Parameter(Mandatory)][string]$OutputDirectory,
    [string[]]$PluginDirectories = @()
)

$ErrorActionPreference = 'Stop'
if (Get-Process Nskry -ErrorAction SilentlyContinue) { throw 'Exit the active Nskry instance before running this test.' }
$exe = (Resolve-Path -LiteralPath $Executable).Path
$output = [IO.Path]::GetFullPath($OutputDirectory)
if (Test-Path -LiteralPath $output) { throw 'Use a new output directory.' }
Add-Type -Path (Join-Path $PSScriptRoot 'settings_resource_probe.cs')
Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing.Common
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class CaptureTestWindow {
    private delegate bool WindowVisitor(IntPtr window, IntPtr ignored);
    [DllImport("user32.dll")]
    private static extern bool EnumChildWindows(IntPtr window, WindowVisitor visitor, IntPtr ignored);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern int GetClassName(IntPtr window, System.Text.StringBuilder result, int length);
    [DllImport("user32.dll")]
    private static extern int GetDlgCtrlID(IntPtr window);
    [DllImport("user32.dll")]
    public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr value);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern IntPtr SendMessageTimeout(IntPtr window, uint message, IntPtr value,
        string text, uint flags, uint timeoutMs, out IntPtr result);
    [DllImport("user32.dll", CharSet = CharSet.Unicode, EntryPoint = "SendMessageTimeoutW")]
    public static extern IntPtr ReadWindowText(IntPtr window, uint message, IntPtr value,
        System.Text.StringBuilder text, uint flags, uint timeoutMs, out IntPtr result);
    public static IntPtr FindEdit(IntPtr parent, bool fileName) {
        IntPtr result = IntPtr.Zero;
        EnumChildWindows(parent, (window, ignored) => {
            int id = GetDlgCtrlID(window);
            if (fileName && id != 1001 && id != 0x480) return true;
            var type = new System.Text.StringBuilder(32);
            GetClassName(window, type, type.Capacity);
            if (type.ToString() != "Edit") return true;
            result = window;
            return false;
        }, IntPtr.Zero);
        return result;
    }
}
'@

function Wait-For([scriptblock]$Probe, [string]$Label) {
    $clock = [Diagnostics.Stopwatch]::StartNew()
    while ($clock.ElapsedMilliseconds -lt 8000) {
        $result = & $Probe
        if ($result) { return $result }
        Start-Sleep -Milliseconds 50
    }
    throw "Timed out waiting for $Label."
}

function Find-CoreWindow([string]$Class) {
    $window = [SettingsResourceProbe]::FindWindow($core.Id, $false, $Class, $null)
    if ($window -ne [IntPtr]::Zero) { return $window }
}

function Post([IntPtr]$Window, [int]$Message, [int]$Value, [int]$Position = 0) {
    if (![SettingsResourceProbe]::PostMessage($Window, $Message, [IntPtr]$Value, [IntPtr]$Position)) {
        throw "Could not dispatch message $Message to the test window."
    }
}

function Select-Region([string]$Shortcut) {
    [Windows.Forms.SendKeys]::SendWait($Shortcut)
    $selection = Wait-For { Find-CoreWindow 'NskrySelectionWindow' } 'selection from the configured capture hotkey'
    $x = $origin.X - $desktop.Left + 40
    $y = $origin.Y - $desktop.Top + 40
    $first = ($y -shl 16) -bor $x
    $last = (($y + 120) -shl 16) -bor ($x + 160)
    Post $selection 0x0201 1 $first
    Post $selection 0x0200 1 $last
    Post $selection 0x0202 0 $last
    $selection
}

$packages = foreach ($package in $PluginDirectories) {
    $source = (Resolve-Path -LiteralPath $package).Path
    $manifest = Get-Content -LiteralPath (Join-Path $source 'manifest.json') -Raw | ConvertFrom-Json
    [pscustomobject]@{ Id = $manifest.id; Version = $manifest.version; Source = $source }
}
$hasOcr = 'nskry-ocr' -in $packages.Id -and 'nskry-ocr-provider' -in $packages.Id
if ($PluginDirectories -and !$hasOcr) { throw 'For OCR, provide both the extraction plugin and the local provider packages.' }

foreach ($mode in 'baseline', 'settings-open') {
    $profile = Join-Path $output $mode
    $config = New-Item -ItemType Directory -Path (Join-Path $profile 'Nskry/config') -Force
    $hotkeys = @{ 'core.capture' = 'Ctrl+Alt+Shift+F11'; 'core.exit' = ''; 'core.monitor' = '' }
    if ($hasOcr) { $hotkeys['plugin.nskry-ocr.launch'] = 'Ctrl+Alt+Shift+F10' }
    @{ general = @{ run_at_startup = $false; show_startup_hint = $false; notifications = $false; language = 'en' }; hotkeys = $hotkeys } |
        ConvertTo-Json | Set-Content -LiteralPath (Join-Path $config.FullName 'settings.json') -Encoding utf8
    foreach ($package in $packages) {
        $installed = New-Item -ItemType Directory -Path (Join-Path $profile "Nskry/plugins/$($package.Id)") -Force
        Get-ChildItem -LiteralPath $package.Source -Force | Copy-Item -Destination $installed.FullName -Recurse
    }
    if ($packages) {
        $registry = foreach ($package in $packages) {
            @{ id = $package.Id; version = $package.Version; enabled = $true; source_type = 'local'; install_path = "plugins/$($package.Id)" }
        }
        @{ schema = 1; plugins = @($registry) } | ConvertTo-Json -Depth 4 |
            Set-Content -LiteralPath (Join-Path $profile 'Nskry/plugin-registry.json') -Encoding utf8
    }
    $start = [Diagnostics.ProcessStartInfo]::new($exe)
    $start.UseShellExecute = $false
    $start.Environment['LOCALAPPDATA'] = $profile
    $start.ArgumentList.Add('--settings-poc')
    if ($mode -eq 'settings-open') { $start.ArgumentList.Add('--open-settings') }
    $core = [Diagnostics.Process]::Start($start)
    $main = [IntPtr]::Zero
    $dialog = [IntPtr]::Zero
    $target = $null
    $previousDpi = [CaptureTestWindow]::SetThreadDpiAwarenessContext([IntPtr](-4))
    try {
        if ($previousDpi -eq [IntPtr]::Zero) { throw 'Could not enable physical screen coordinates.' }
        $main = Wait-For {
            $window = [SettingsResourceProbe]::FindWindow($core.Id, $true, 'NskryMain', $null)
            if ($window -ne [IntPtr]::Zero) { $window }
        } 'Core main window'
        $settingsPid = if ($mode -eq 'settings-open') {
            Wait-For {
                foreach ($item in [SettingsResourceProbe]::Descendants($core.Id, [SettingsResourceProbe]::Snapshot())) {
                    if ($item.Name -ne 'Nskry.Settings.exe') { continue }
                    $window = [SettingsResourceProbe]::FindWindow($item.Pid, $false, $null, 'Nskry Settings (Preview)')
                    if ($window -ne [IntPtr]::Zero) { $item.Pid }
                }
            } 'WinUI Settings child'
        }
        # A known solid target avoids collecting pixels from other desktop apps.
        $display = [Windows.Forms.Screen]::PrimaryScreen.WorkingArea
        $desktop = [Windows.Forms.SystemInformation]::VirtualScreen
        $target = [Windows.Forms.Form]::new()
        $target.StartPosition = [Windows.Forms.FormStartPosition]::Manual
        $target.FormBorderStyle = [Windows.Forms.FormBorderStyle]::None
        $target.ShowInTaskbar = $false
        $target.TopMost = $true
        $target.BackColor = [Drawing.Color]::FromArgb(20, 180, 70)
        $target.SetBounds($display.Left + 32, $display.Top + 32, 360, 280)
        if ($hasOcr) {
            $textTarget = [Windows.Forms.Label]::new()
            $textTarget.Text = 'TEST 42'
            $textTarget.ForeColor = [Drawing.Color]::Black
            $textTarget.BackColor = [Drawing.Color]::White
            $textTarget.Font = [Drawing.Font]::new('Segoe UI', 24, [Drawing.FontStyle]::Bold, [Drawing.GraphicsUnit]::Pixel)
            $textTarget.SetBounds(44, 48, 148, 36)
            $target.Controls.Add($textTarget)
        }
        $target.Show()
        $target.Activate()
        $target.Update()
        $origin = $target.PointToScreen([Drawing.Point]::Empty)
        $pixelProbe = [Drawing.Bitmap]::new(1, 1)
        $probeGraphics = [Drawing.Graphics]::FromImage($pixelProbe)
        try {
            [void](Wait-For {
                [Windows.Forms.Application]::DoEvents()
                $probeGraphics.CopyFromScreen($origin.X + 120, $origin.Y + 100, 0, 0, $pixelProbe.Size)
                $pixelProbe.GetPixel(0, 0).ToArgb() -eq $target.BackColor.ToArgb()
            } 'visible test target')
        } finally { $probeGraphics.Dispose(); $pixelProbe.Dispose() }
        $selection = Select-Region '^%+{F11}'
        Start-Sleep -Milliseconds 200
        if ([SettingsResourceProbe]::GetForegroundWindow() -ne $selection) { throw 'Selection window lost focus.' }
        [Windows.Forms.SendKeys]::SendWait('^s')
        $dialog = Wait-For {
            $window = [SettingsResourceProbe]::FindWindow($core.Id, $false, '#32770', "Nskry $([char]0x2014) Save Screenshot")
            if ($window -ne [IntPtr]::Zero) { $window }
        } 'screenshot save dialog'
        $fileName = Wait-For {
            $edit = [CaptureTestWindow]::FindEdit($dialog, $true)
            if ($edit -ne [IntPtr]::Zero) { $edit }
        } 'screenshot file-name control'
        $png = Join-Path $profile 'capture.png'
        $result = [IntPtr]::Zero
        $setText = [CaptureTestWindow]::SendMessageTimeout($fileName, 0x000c, [IntPtr]::Zero, $png, 2, 2000, [ref]$result)
        if ($setText -eq [IntPtr]::Zero -or $result -eq [IntPtr]::Zero) { throw 'Could not set the capture file name.' }
        $save = [SettingsResourceProbe]::GetDlgItem($dialog, 1)
        if ($save -eq [IntPtr]::Zero) { throw 'Screenshot save dialog has no confirmation button.' }
        Post $save 0x00F5 0
        [void](Wait-For { (Test-Path -LiteralPath $png) -and !(Find-CoreWindow '#32770') } 'saved PNG')
        $image = [Drawing.Bitmap]::new($png)
        try {
            if ($image.Width -ne 160 -or $image.Height -ne 120) { throw 'Saved capture dimensions did not match the drag.' }
            $pixel = $image.GetPixel(80, 60)
            if ($pixel.G -lt 130 -or $pixel.R -gt 75 -or $pixel.B -gt 110) { throw 'The saved PNG did not contain the test target.' }
            $activeSettings = @([SettingsResourceProbe]::Descendants($core.Id, [SettingsResourceProbe]::Snapshot()) |
                Where-Object Name -eq 'Nskry.Settings.exe' | Select-Object -ExpandProperty Pid)
            if ($settingsPid -and $settingsPid -notin $activeSettings) { throw 'Settings exited during capture.' }
            if (!$settingsPid -and $activeSettings) { throw 'Settings unexpectedly opened in the baseline.' }
            [pscustomobject]@{
                Mode = $mode
                CorePid = $core.Id
                SettingsPid = $settingsPid
                Width = $image.Width
                Height = $image.Height
                CenterPixel = $pixel.ToArgb().ToString('X8')
                File = $png
                CoreSha256 = (Get-FileHash -LiteralPath $exe).Hash
            } | Export-Csv -LiteralPath (Join-Path $output 'capture.csv') -NoTypeInformation -Append
        } finally { $image.Dispose() }
        if ($hasOcr) {
            $target.Activate()
            $target.Update()
            [void](Select-Region '^%+{F10}')
            $ocr = Wait-For { Find-CoreWindow 'NskryOcrResult' } 'OCR result in the same Core'
            $edit = Wait-For {
                $window = [CaptureTestWindow]::FindEdit($ocr, $false)
                if ($window -ne [IntPtr]::Zero) { $window }
            } 'recognized text control'
            $recognized = [Text.StringBuilder]::new(256)
            $result = [IntPtr]::Zero
            $read = [CaptureTestWindow]::ReadWindowText($edit, 0x000d, [IntPtr]256, $recognized, 2, 2000, [ref]$result)
            if ($read -eq [IntPtr]::Zero -or $recognized.ToString() -notmatch '^TEST\s*42\s*$') { throw "OCR output: $recognized" }
            $activeSettings = @([SettingsResourceProbe]::Descendants($core.Id, [SettingsResourceProbe]::Snapshot()) |
                Where-Object Name -eq 'Nskry.Settings.exe' | Select-Object -ExpandProperty Pid)
            if ($settingsPid -and $settingsPid -notin $activeSettings) { throw 'Settings exited during OCR.' }
            [pscustomobject]@{ Mode = $mode; CorePid = $core.Id; SettingsPid = $settingsPid; Text = $recognized.ToString() } |
                Export-Csv -LiteralPath (Join-Path $output 'ocr.csv') -NoTypeInformation -Append
            Post $ocr 0x0010 0
        }
    } finally {
        if ($target) { $target.Dispose() }
        if ($previousDpi -ne [IntPtr]::Zero) { [void][CaptureTestWindow]::SetThreadDpiAwarenessContext($previousDpi) }
        if ($dialog -ne [IntPtr]::Zero) {
            [void][SettingsResourceProbe]::PostMessage($dialog, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
        }
        if (!$core.HasExited -and $main -ne [IntPtr]::Zero) {
            [void][SettingsResourceProbe]::PostMessage($main, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
        }
        if (!$core.WaitForExit(5000)) { $core.Kill(); $core.WaitForExit() }
        $core.Dispose()
    }
}
