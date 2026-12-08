[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Executable,
    [Parameter(Mandatory)][string]$OutputDirectory,
    [string[]]$PluginDirectories = @(),
    [string]$OfflineLanguagePacks,
    [ValidateRange(1, 100)][int]$Rounds = 1
)

$ErrorActionPreference = 'Stop'
if (Get-Process Nscry -ErrorAction SilentlyContinue) { throw 'Exit the active Nscry instance before running this test.' }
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
    [StructLayout(LayoutKind.Sequential)]
    public struct MemoryStatus {
        public uint Length, Load;
        public ulong TotalPhysical, AvailablePhysical, TotalCommit, AvailableCommit;
        public ulong TotalVirtual, AvailableVirtual, AvailableExtendedVirtual;
    }
    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool GlobalMemoryStatusEx(ref MemoryStatus status);
    public static MemoryStatus ReadMemoryStatus() {
        var status = new MemoryStatus { Length = (uint)Marshal.SizeOf<MemoryStatus>() };
        if (!GlobalMemoryStatusEx(ref status))
            throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());
        return status;
    }
    private delegate bool WindowVisitor(IntPtr window, IntPtr ignored);
    [DllImport("user32.dll")]
    private static extern bool EnumChildWindows(IntPtr window, WindowVisitor visitor, IntPtr ignored);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern int GetClassName(IntPtr window, System.Text.StringBuilder result, int length);
    [DllImport("user32.dll")]
    private static extern int GetDlgCtrlID(IntPtr window);
    [DllImport("user32.dll")]
    private static extern bool IsWindowVisible(IntPtr window);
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
            if (fileName && (!IsWindowVisible(window) || (id != 1001 && id != 0x480))) return true;
            var type = new System.Text.StringBuilder(32);
            GetClassName(window, type, type.Capacity);
            if (type.ToString() != "Edit") return true;
            result = window;
            return false;
        }, IntPtr.Zero);
        return result;
    }
    public static IntPtr[] FindStatics(IntPtr parent) {
        var result = new System.Collections.Generic.List<IntPtr>();
        EnumChildWindows(parent, (window, ignored) => {
            var type = new System.Text.StringBuilder(32);
            GetClassName(window, type, type.Capacity);
            if (type.ToString() == "Static") result.Add(window);
            return true;
        }, IntPtr.Zero);
        return result.ToArray();
    }
}
'@

function Wait-For([scriptblock]$Probe, [string]$Label, [int]$TimeoutMs = 8000) {
    $clock = [Diagnostics.Stopwatch]::StartNew()
    while ($clock.ElapsedMilliseconds -lt $TimeoutMs) {
        $result = & $Probe
        if ($result) { return $result }
        Start-Sleep -Milliseconds 50
    }
    $windows = if ($core -and !$core.HasExited) { [SettingsResourceProbe]::DescribeWindows($core.Id) }
    throw "Timed out waiting for $Label. Test Core windows: $windows"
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

function Select-Region([string]$Shortcut, [string]$Workflow) {
    $clock = [Diagnostics.Stopwatch]::StartNew()
    [Windows.Forms.SendKeys]::SendWait($Shortcut)
    $selection = Wait-For { Find-CoreWindow 'NskrySelectionWindow' } "selection from $Shortcut"
    Write-Timing "$Workflow overlay" $clock
    $x = $origin.X - $desktop.Left + 40
    $y = $origin.Y - $desktop.Top + 40
    $first = ($y -shl 16) -bor $x
    $last = (($y + 120) -shl 16) -bor ($x + 160)
    Post $selection 0x0201 1 $first
    Post $selection 0x0200 1 $last
    Post $selection 0x0202 0 $last
    $selection
}

function Write-Timing([string]$Stage, [Diagnostics.Stopwatch]$Clock) {
    [pscustomobject]@{ Round = $run.Round; Mode = $mode; Stage = $Stage; Milliseconds = [math]::Round($Clock.Elapsed.TotalMilliseconds, 2) } |
        Export-Csv -LiteralPath (Join-Path $output 'timing.csv') -NoTypeInformation -Append
}
function Read-ControlText([IntPtr]$Window) {
    if ($Window -eq [IntPtr]::Zero) { return '' }
    $buffer = [Text.StringBuilder]::new(512)
    $result = [IntPtr]::Zero
    $read = [CaptureTestWindow]::ReadWindowText($Window, 0x000d, [IntPtr]512, $buffer, 2, 2000, [ref]$result)
    if ($read -eq [IntPtr]::Zero) { throw 'Could not read test control.' }
    $buffer.ToString()
}

function Assert-SettingsChild {
    $active = @([SettingsResourceProbe]::Descendants($core.Id, [SettingsResourceProbe]::Snapshot()) |
        Where-Object Name -eq 'Nscry.Settings.exe' | Select-Object -ExpandProperty Pid)
    if ($settingsPid -and $settingsPid -notin $active) { throw 'Settings exited during the workflow.' }
    if (!$settingsPid -and $active) { throw 'Settings unexpectedly opened in the baseline.' }
}

function Set-SaveDialogPath([IntPtr]$Window, [string]$File) {
    $edit = Wait-For {
        $control = [CaptureTestWindow]::FindEdit($Window, $true)
        if ($control -ne [IntPtr]::Zero) { $control }
    } 'save file-name control'
    $result = [IntPtr]::Zero
    $sent = [CaptureTestWindow]::SendMessageTimeout($edit, 0x000c, [IntPtr]::Zero, $File, 2, 2000, [ref]$result)
    if ($sent -eq [IntPtr]::Zero -or $result -eq [IntPtr]::Zero -or (Read-ControlText $edit) -ne $File) {
        throw "Save dialog did not accept the output path: $File"
    }
    $save = [SettingsResourceProbe]::GetDlgItem($Window, 1)
    if ($save -eq [IntPtr]::Zero -or
        ![SettingsResourceProbe]::PostMessage($Window, 0x0111, [IntPtr]1, $save)) {
        throw 'Could not confirm the Save dialog.'
    }
}

$packages = foreach ($package in $PluginDirectories) {
    $source = (Resolve-Path -LiteralPath $package).Path
    $manifest = Get-Content -LiteralPath (Join-Path $source 'manifest.json') -Raw | ConvertFrom-Json
    [pscustomobject]@{ Id = $manifest.id; Version = $manifest.version; Source = $source }
}
$hasOcr = 'nskry-ocr' -in $packages.Id -and 'nskry-ocr-provider' -in $packages.Id
$hasRecord = 'nskry-record' -in $packages.Id
$hasTranslation = 'nskry-translate' -in $packages.Id
$hasScroll = 'nskry-scroll' -in $packages.Id
if ('nskry-ocr' -in $packages.Id -and !$hasOcr) { throw 'For OCR, provide both the extraction plugin and the local provider packages.' }
if ($hasTranslation) {
    if (!$hasOcr -or !$OfflineLanguagePacks) { throw 'Translation requires the local provider, OCR plugin and offline language packs.' }
    $packs = (Resolve-Path -LiteralPath $OfflineLanguagePacks).Path
    $preferences = Get-ItemProperty 'HKCU:/Software/Nskry/Plugins/nskry-translate' -ErrorAction SilentlyContinue
    if ([int]$preferences.PreferredProviderV1 -ne 0 -or [int]$preferences.UseOcrPluginV1 -ne 0) {
        throw 'Translation requires default offline preferences; existing user preferences were left intact.'
    }
    if ([string]$preferences.ModelRoot) {
        $registeredPacks = (Resolve-Path -LiteralPath $preferences.ModelRoot).Path
        if ($registeredPacks -ne $packs) { throw "Pass the existing offline language-pack directory as -OfflineLanguagePacks: $registeredPacks" }
    }
    $translationPackage = ($packages | Where-Object Id -eq 'nskry-translate').Source
    if (!(Test-Path -LiteralPath (Join-Path $translationPackage 'engine/nskry-translate-worker.exe'))) {
        throw 'The translation package has no offline worker.'
    }
}

$settingsExe = Join-Path (Split-Path $exe) 'settings-poc/Nscry.Settings.exe'
[void](New-Item -ItemType Directory -Path $output)
@{
    Rounds = $Rounds
    Core = (Get-FileHash -LiteralPath $exe).Hash
    Settings = (Get-FileHash -LiteralPath $settingsExe).Hash
    Plugins = @($packages | Select-Object Id, Version)
    StartedUtc = [DateTime]::UtcNow.ToString('o')
} | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $output 'metadata.json')

$schedule = for ($round = 1; $round -le $Rounds; $round++) {
    $order = if ($round % 2) { 'baseline', 'settings-open' } else { 'settings-open', 'baseline' }
    foreach ($scheduledMode in $order) { @{ Round = $round; Mode = $scheduledMode } }
}
foreach ($run in $schedule) {
    $mode = $run.Mode
    $directory = if ($Rounds -eq 1) { $mode } else { "round-$($run.Round)-$mode" }
    $profile = Join-Path $output $directory
    $config = New-Item -ItemType Directory -Path (Join-Path $profile 'Nskry/config') -Force
    $hotkeys = @{ 'core.capture' = 'Ctrl+Alt+Shift+F11'; 'core.save' = 'F6'; 'core.exit' = ''; 'core.monitor' = '' }
    if ($hasOcr) { $hotkeys['plugin.nskry-ocr.launch'] = 'Ctrl+Alt+Shift+F10' }
    if ($hasRecord) { $hotkeys['plugin.nskry-record.launch'] = 'Ctrl+Alt+Shift+F2' }
    if ($hasTranslation) { $hotkeys['plugin.nskry-translate.launch'] = 'Ctrl+Alt+Shift+F8' }
    if ($hasScroll) { $hotkeys['plugin.nskry-scroll.launch'] = 'Ctrl+Alt+Shift+F7' }
    @{ general = @{ run_at_startup = $false; show_startup_hint = $false; notifications = $false; language = 'en' }; hotkeys = $hotkeys } |
        ConvertTo-Json | Set-Content -LiteralPath (Join-Path $config.FullName 'settings.json') -Encoding utf8
    foreach ($package in $packages) {
        $installed = New-Item -ItemType Directory -Path (Join-Path $profile "Nskry/plugins/$($package.Id)") -Force
        Get-ChildItem -LiteralPath $package.Source -Force | Copy-Item -Destination $installed.FullName -Recurse
    }
    if ($hasTranslation -and !$registeredPacks) {
        $languageDirectory = Join-Path $profile 'Nskry/plugins/nskry-translate/languages'
        [void](New-Item -ItemType Directory -Path $languageDirectory -Force)
        Get-ChildItem -LiteralPath $packs | Copy-Item -Destination $languageDirectory -Recurse -Force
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
    $scrollImage = $null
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
                    if ($item.Name -ne 'Nscry.Settings.exe') { continue }
                    $window = [SettingsResourceProbe]::FindWindow($item.Pid, $false, $null, 'Nscry Settings (Preview)')
                    if ($window -ne [IntPtr]::Zero) { $item.Pid }
                }
            } 'WinUI Settings child'
        }
        if ($settingsPid) {
            # The preview title can be set before the last activation pass.
            # Settle before showing the target so a late activation cannot cover it.
            Start-Sleep -Milliseconds 1000
        }
        # A known solid target avoids collecting pixels from other desktop apps.
        $display = [Windows.Forms.Screen]::PrimaryScreen.WorkingArea
        $desktop = [Windows.Forms.SystemInformation]::VirtualScreen
        $target = [Windows.Forms.Form]::new()
        $target.Text = 'Nscry fixture target'
        $target.StartPosition = [Windows.Forms.FormStartPosition]::Manual
        $target.FormBorderStyle = [Windows.Forms.FormBorderStyle]::None
        $target.ShowInTaskbar = $true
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
                $color = $pixelProbe.GetPixel(0, 0)
                $color.G -ge 130 -and $color.R -le 75 -and $color.B -le 110
            } 'visible test target')
        } finally { $probeGraphics.Dispose(); $pixelProbe.Dispose() }
        $selection = Select-Region '^%+{F11}' 'Screenshot'
        $clock = [Diagnostics.Stopwatch]::StartNew()
        Post $selection 0x0100 0x75
        $dialog = Wait-For {
            $window = [SettingsResourceProbe]::FindWindow($core.Id, $false, '#32770', "Nscry $([char]0x2014) Save Screenshot")
            if ($window -ne [IntPtr]::Zero) { $window }
        } 'screenshot save dialog'
        Write-Timing 'Save dialog' $clock
        $png = Join-Path $profile 'capture.png'
        $clock.Restart()
        Set-SaveDialogPath $dialog $png
        [void](Wait-For {
            if (Find-CoreWindow '#32770') { return }
            try {
                $stream = [IO.File]::Open($png, 'Open', 'Read', 'None')
                try { $stream.Length -gt 8 } finally { $stream.Dispose() }
            } catch [IO.IOException] {}
        } "saved PNG at $png")
        Write-Timing 'PNG saved' $clock
        $image = [Drawing.Bitmap]::new($png)
        try {
            if ($image.Width -ne 160 -or $image.Height -ne 120) { throw 'Saved capture dimensions did not match the drag.' }
            $pixel = $image.GetPixel(80, 60)
            if ($pixel.G -lt 130 -or $pixel.R -gt 75 -or $pixel.B -gt 110) { throw 'The saved PNG did not contain the test target.' }
            Assert-SettingsChild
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
            [void](Select-Region '^%+{F10}' 'OCR')
            $clock.Restart()
            $ocr = Wait-For { Find-CoreWindow 'NskryOcrResult' } 'OCR result in the same Core'
            $edit = Wait-For {
                $window = [CaptureTestWindow]::FindEdit($ocr, $false)
                if ($window -ne [IntPtr]::Zero) { $window }
            } 'recognized text control'
            $recognized = Read-ControlText $edit
            if ($recognized -notmatch '^TEST\s*42\s*$') { throw "OCR output: $recognized" }
            Write-Timing 'OCR result' $clock
            Assert-SettingsChild
            [pscustomobject]@{ Mode = $mode; CorePid = $core.Id; SettingsPid = $settingsPid; Text = $recognized } |
                Export-Csv -LiteralPath (Join-Path $output 'ocr.csv') -NoTypeInformation -Append
            Post $ocr 0x0010 0
            [void](Wait-For { !(Find-CoreWindow 'NskryOcrResult') } 'OCR window closure')
        }
        if ($hasRecord) {
            $target.Activate()
            $target.Update()
            [void](Select-Region '^%+{F2}' 'Recording')
            $record = Wait-For { Find-CoreWindow 'NskryRecordControlV1' } 'recording setup'
            Post $record 0x0111 1
            Start-Sleep -Seconds 2
            Assert-SettingsChild
            $clock.Restart()
            Post $record 0x0111 2
            $stopped = [SettingsResourceProbe]::GetDlgItem($record, 2)
            [void](Wait-For { (Read-ControlText $stopped) -match 'Copy file|复制文件' } 'completed recording')
            Write-Timing 'Recording finalized' $clock
            Post $record 0x0111 1
            $dialog = Wait-For { Find-CoreWindow '#32770' } 'recording save dialog'
            $recordPath = Join-Path $profile 'recording.mp4'
            Set-SaveDialogPath $dialog $recordPath
            $closeRecording = [SettingsResourceProbe]::GetDlgItem($record, 3)
            $mp4 = Wait-For {
                $file = Get-Item -LiteralPath $recordPath -ErrorAction SilentlyContinue
                if ($file -and $file.Length -gt 0 -and (Read-ControlText $closeRecording) -match '^Close$|^关闭$') { $file }
            } 'saved recording'
            Assert-SettingsChild
            [pscustomobject]@{ Mode = $mode; CorePid = $core.Id; SettingsPid = $settingsPid; Mp4Bytes = $mp4.Length } |
                Export-Csv -LiteralPath (Join-Path $output 'record.csv') -NoTypeInformation -Append
            Post $record 0x0111 3
            [void](Wait-For { !(Find-CoreWindow 'NskryRecordControlV1') } 'recording window closure')
        }
        if ($hasTranslation) {
            $memory = [CaptureTestWindow]::ReadMemoryStatus()
            [pscustomobject]@{
                Round = $run.Round
                Mode = $mode
                AvailablePhysicalMiB = [math]::Round($memory.AvailablePhysical / 1MB, 2)
                AvailableCommitMiB = [math]::Round($memory.AvailableCommit / 1MB, 2)
            } | Export-Csv -LiteralPath (Join-Path $output 'translation-memory.csv') -NoTypeInformation -Append
            $target.Activate()
            $target.Update()
            [void](Select-Region '^%+{F8}' 'Translation')
            $clock.Restart()
            $translation = Wait-For { Find-CoreWindow 'NskryTranslateV1' } 'translation window in Core'
            try {
                $translated = Wait-For {
                    $value = Read-ControlText ([SettingsResourceProbe]::GetDlgItem($translation, 11))
                    if ($value -match '[\u3400-\u9fff]') { $value }
                } 'offline Chinese translation' 20000
            } catch {
                $translationStatus = Read-ControlText ([SettingsResourceProbe]::GetDlgItem($translation, 14))
                $sourcePreview = Read-ControlText ([SettingsResourceProbe]::GetDlgItem($translation, 10))
                throw "Offline translation did not complete. Status: $translationStatus; Source: $sourcePreview"
            }
            Write-Timing 'Offline translation result' $clock
            $source = Read-ControlText ([SettingsResourceProbe]::GetDlgItem($translation, 10))
            if ($source -notmatch 'TEST\s*42') { throw "Unexpected translation source: $source" }
            Assert-SettingsChild
            [pscustomobject]@{ Mode = $mode; CorePid = $core.Id; SettingsPid = $settingsPid; Source = $source; Text = $translated } |
                Export-Csv -LiteralPath (Join-Path $output 'translation.csv') -NoTypeInformation -Append
            Post $translation 0x0010 0
        }
        if ($hasScroll) {
            $scrollImage = [Drawing.Bitmap]::new(180, 320)
            $random = [Random]::new(618)
            $graphics = [Drawing.Graphics]::FromImage($scrollImage)
            try {
                for ($y = 0; $y -lt 320; $y += 8) {
                    for ($x = 0; $x -lt 180; $x += 12) {
                        $brush = [Drawing.SolidBrush]::new([Drawing.Color]::FromArgb($random.Next(256), $random.Next(256), $random.Next(256)))
                        try { $graphics.FillRectangle($brush, $x, $y, 12, 8) } finally { $brush.Dispose() }
                    }
                }
            } finally { $graphics.Dispose() }
            $viewport = [Windows.Forms.Panel]::new()
            $viewport.SetBounds(35, 35, 180, 130)
            $picture = [Windows.Forms.PictureBox]::new()
            $picture.Image = $scrollImage
            $picture.SetBounds(0, 0, 180, 320)
            $viewport.Controls.Add($picture)
            $target.Controls.Add($viewport)
            $viewport.BringToFront()
            $target.Activate()
            $target.Update()
            [Windows.Forms.Application]::DoEvents()
            Start-Sleep -Milliseconds 300
            [void](Select-Region '^%+{F7}' 'Scrolling')
            $scroll = Wait-For { Find-CoreWindow 'NskryScrollPanel' } 'long screenshot panel'
            $direction = [SettingsResourceProbe]::GetDlgItem($scroll, 108)
            if ($direction -eq [IntPtr]::Zero) { throw 'Long screenshot direction control unavailable.' }
            Post $direction 0x014e 0
            Post $scroll 0x0111 (108 -bor (1 -shl 16))
            Post $scroll 0x0111 105
            Start-Sleep -Milliseconds 900
            $clock.Restart()
            $picture.Top = -32
            $target.Update()
            [Windows.Forms.Application]::DoEvents()
            $stitched = Wait-For {
                foreach ($control in [CaptureTestWindow]::FindStatics($scroll)) {
                    $value = Read-ControlText $control
                    if ($value -match '(\d+)\s*×\s*(\d+)\s*px' -and [int]$Matches[1] -eq 160 -and [int]$Matches[2] -gt 120) {
                        $value.Split("`n")[0]
                        break
                    }
                }
            } 'first stitch with growth beyond the selection'
            Write-Timing 'First stitch' $clock
            Assert-SettingsChild
            [pscustomobject]@{ Mode = $mode; CorePid = $core.Id; SettingsPid = $settingsPid; Dimensions = $stitched } |
                Export-Csv -LiteralPath (Join-Path $output 'scroll.csv') -NoTypeInformation -Append
            Post $scroll 0x0111 104
        }
    } catch {
        [pscustomobject]@{ Round = $run.Round; Mode = $mode; Error = $_.Exception.Message } |
            Export-Csv -LiteralPath (Join-Path $output 'failures.csv') -NoTypeInformation -Append
        throw
    } finally {
        if ($target) { $target.Dispose() }
        if ($scrollImage) { $scrollImage.Dispose() }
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
