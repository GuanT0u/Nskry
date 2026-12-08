# Run in an unlocked interactive Windows session with 64-bit PowerShell 7.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Executable,
    [Parameter(Mandatory)][string]$OutputDirectory,
    [Parameter(Mandatory)][string]$BuildCommit,
    [string[]]$PluginDirectories = @(),
    [ValidateRange(1, 100)][int]$RoundsPerBatch = 15,
    [ValidateRange(0, 3600)][int]$BaselineSeconds = 90,
    [ValidateRange(0, 1000)][int]$FourPageLoops = 30,
    [ValidateSet(1, 5, 30)][int]$CloseSampleSeconds = 30,
    [ValidateRange(1,100)][int[]]$CloseThirtySecondRounds,
    [string]$HandleInventoryExecutable,
    [ValidateRange(1, 100)][int[]]$HandleInventoryRounds,
    [switch]$NavigationHandleInventory,
    [switch]$LongSessionRegionInventory,
    [ValidateRange(0, 7200)][int]$LongSessionSeconds = 0,
    [ValidateSet('Mixed', 'Idle', 'Navigation', 'Save')][string]$LongSessionWorkload = 'Mixed',
    [ValidateRange(0, 100)][int]$HotkeySaveSmokeRounds = 0,
    [switch]$MeasureInteractiveReady,
    [ValidateSet('Focused', 'Unfocused', 'Minimized')][string]$IdleComparisonState,
    [switch]$IdleAfterClose,
    [switch]$IdleSettingsFirst,
    [switch]$GpuCounters,
    [switch]$FixtureOpenCommand,
    [ValidateSet('Win32', 'WinUI', 'Win32-WinUI-Win32-WinUI')][string]$BatchOrder = 'Win32-WinUI-Win32-WinUI',
    [ValidateRange(1, 4)][int]$FirstBatch = 1
)

$ErrorActionPreference = 'Stop'
if (!( [Environment]::Is64BitProcess ) -or $PSVersionTable.PSVersion.Major -lt 7) { throw 'Use 64-bit PowerShell 7.' }
$exe = (Resolve-Path -LiteralPath $Executable).Path
$companion = Join-Path (Split-Path $exe -Parent) 'settings-poc/Nscry.Settings.exe'
$inventory = if ($HandleInventoryExecutable) { (Resolve-Path -LiteralPath $HandleInventoryExecutable).Path }
if ($NavigationHandleInventory -and (!$inventory -or !$FourPageLoops)) {
    throw 'Navigation snapshots require an inventory executable and at least one four-page loop.'
}
if ($LongSessionRegionInventory -and (!$inventory -or $LongSessionSeconds -lt 720)) {
    throw 'Long-session region snapshots require the inventory executable and a session of at least 720 seconds.'
}
if ($LongSessionSeconds -and ($BatchOrder -ne 'WinUI' -or $FourPageLoops -or $FirstBatch -ne 1)) {
    throw 'Long sessions require -BatchOrder WinUI -FourPageLoops 0.'
}
if ($HotkeySaveSmokeRounds -and ($BatchOrder -ne 'WinUI' -or $LongSessionSeconds -or $FourPageLoops)) {
    throw 'Hotkey save smoke testing requires -BatchOrder WinUI -FourPageLoops 0 without a long session.'
}
if ($GpuCounters -and !$LongSessionSeconds) { throw 'GPU counter sampling requires a long session.' }
if ($IdleAfterClose -and !$IdleComparisonState) { throw '-IdleAfterClose requires -IdleComparisonState.' }
if ($IdleSettingsFirst -and !$IdleAfterClose) { throw '-IdleSettingsFirst requires -IdleAfterClose.' }
if ($IdleComparisonState -and ($LongSessionWorkload -ne 'Idle' -or !$LongSessionSeconds -or
        $BaselineSeconds -ne $LongSessionSeconds)) {
    throw 'Idle comparison requires equally long Core-only and Settings idle windows.'
}
$output = [IO.Path]::GetFullPath($OutputDirectory)
if (Test-Path -LiteralPath $output) { throw "Use a new output directory: $output" }
$sessionId = [Diagnostics.Process]::GetCurrentProcess().SessionId
if (Get-Process -Name Nscry,Nscry.Settings -ErrorAction SilentlyContinue | Where-Object SessionId -eq $sessionId) {
    throw 'An Nscry instance is already running in this session. Exit it before measuring.'
}
Add-Type -Path (Join-Path $PSScriptRoot 'settings_resource_probe.cs')
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, WindowsBase
[void](New-Item -ItemType Directory -Path $output)

$initial = '{"general":{"show_startup_hint":false,"run_at_startup":false,"notifications":false,"language":"en","theme":"light"},"hotkeys":{"core.capture":"","core.exit":"","core.monitor":""}}'
$packages = foreach ($dir in $PluginDirectories) {
    $path = (Resolve-Path -LiteralPath $dir).Path
    $manifestPath = Join-Path $path 'manifest.json'
    $manifest = Get-Content -Raw -LiteralPath $manifestPath | ConvertFrom-Json
    if ($manifest.runtime.load_policy -ne 'on_demand' -or $manifest.id -notmatch '^[a-zA-Z0-9_-]+$') {
        throw "An inert on-demand plugin fixture is required: $path"
    }
    [pscustomobject]@{ Id = $manifest.id; Source = $path; Version = $manifest.version; ManifestHash = (Get-FileHash $manifestPath).Hash }
}
$os = Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion'
[ordered]@{
    StartedUtc = [DateTime]::UtcNow.ToString('o')
    BuildCommit = $BuildCommit
    Core = Get-FileHash -LiteralPath $exe
    Settings = if (Test-Path -LiteralPath $companion -PathType Leaf) { Get-FileHash -LiteralPath $companion }
    MeasurementScript = Get-FileHash -LiteralPath $PSCommandPath
    Probe = Get-FileHash -LiteralPath (Join-Path $PSScriptRoot 'settings_resource_probe.cs')
    Build = "$($os.CurrentBuildNumber).$($os.UBR)"
    Session = $sessionId
    RoundsPerBatch = $RoundsPerBatch
    BaselineSeconds = $BaselineSeconds
    FourPageLoops = $FourPageLoops
    LongSessionSeconds = $LongSessionSeconds
    LongSessionWorkload = $LongSessionWorkload
    HotkeySaveSmokeRounds = $HotkeySaveSmokeRounds
    MeasureInteractiveReady = [bool]$MeasureInteractiveReady
    IdleComparisonState = $IdleComparisonState
    IdleAfterClose = [bool]$IdleAfterClose
    IdleSettingsFirst = [bool]$IdleSettingsFirst
    GpuCounters = [bool]$GpuCounters
    CloseSampleSeconds = $CloseSampleSeconds
    CloseThirtySecondRounds = @($CloseThirtySecondRounds)
    OpenVia = if ($FixtureOpenCommand) { 'core.settings command in disposable fixture' } else { 'tray' }
    HandleInventory = if ($inventory) { Get-FileHash -LiteralPath $inventory }
    HandleInventoryRounds = @($HandleInventoryRounds)
    NavigationHandleInventory = [bool]$NavigationHandleInventory
    LongSessionRegionInventory = [bool]$LongSessionRegionInventory
    BatchOrder = $BatchOrder
    FirstBatch = $FirstBatch
    Plugins = @($packages)
    InitialConfig = $initial | ConvertFrom-Json
} | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath (Join-Path $output 'metadata.json') -Encoding utf8

function Wait-For([scriptblock]$Read, [string]$Description, [int]$Milliseconds = 6000) {
    $clock = [Diagnostics.Stopwatch]::StartNew()
    while ($clock.ElapsedMilliseconds -lt $Milliseconds) {
        $value = & $Read
        if ($value -is [IntPtr]) {
            if ($value -ne [IntPtr]::Zero) { return $value }
        } elseif ($value) { return $value }
        Start-Sleep -Milliseconds 15
    }
    throw "Timed out waiting for $Description."
}

function Wait-Until($Clock, [int]$Milliseconds) {
    $remaining = $Milliseconds - $Clock.Elapsed.TotalMilliseconds
    if ($remaining -gt 0) { Start-Sleep -Milliseconds ([Math]::Ceiling($remaining)) }
}

function Find-Element($Root, $Property, $Value) {
    $condition = [Windows.Automation.PropertyCondition]::new($Property, $Value)
    try {
        return $Root.FindFirst([Windows.Automation.TreeScope]::Descendants, $condition)
    } catch [Runtime.InteropServices.COMException], [Windows.Automation.ElementNotAvailableException] {
        return $null
    }
}

function By-Id($Root, [string]$Id) {
    Find-Element $Root ([Windows.Automation.AutomationElement]::AutomationIdProperty) $Id
}

function New-Profile([string]$Name) {
    $profilePath = Join-Path $output "profile-$Name"
    $config = New-Item -ItemType Directory -Path (Join-Path $profilePath 'Nskry/config') -Force
    Set-Content -LiteralPath (Join-Path $config.FullName 'settings.json') -Value $initial -Encoding utf8
    foreach ($package in $packages) {
        $target = New-Item -ItemType Directory -Path (Join-Path $profilePath "Nskry/plugins/$($package.Id)") -Force
        Get-ChildItem -LiteralPath $package.Source -Force | Copy-Item -Destination $target.FullName -Recurse
    }
    return $profilePath
}

function Start-Core([string]$Mode, [string]$ProfilePath) {
    $start = [Diagnostics.ProcessStartInfo]::new($exe)
    $start.UseShellExecute = $false
    $start.Environment['LOCALAPPDATA'] = $ProfilePath
    if ($Mode -eq 'WinUI') {
        if (!(Test-Path -LiteralPath $companion -PathType Leaf)) { throw "Missing $companion" }
        $start.ArgumentList.Add('--settings-poc')
    }
    [Diagnostics.Process]::Start($start)
}

function Stop-Core($Core, [IntPtr]$MainWindow) {
    if (!$Core.HasExited) {
        if ($MainWindow -ne [IntPtr]::Zero) {
            [void][SettingsResourceProbe]::PostMessage($MainWindow, 0x10, [IntPtr]::Zero, [IntPtr]::Zero)
        }
        if (!$Core.WaitForExit(5000)) {
            $Core.Kill()
            $Core.WaitForExit()
        }
    }
    $Core.Dispose()
}

function Save-HandleInventory($Context, [string]$Stage) {
    if (!$inventory) { return }
    if ($HandleInventoryRounds -and $Context.Round -notin $HandleInventoryRounds) { return }
    $name = "handles-b$($Context.Batch)-r$($Context.Round)-$Stage.csv"
    & $inventory $Context.Core > (Join-Path $output $name)
    if ($LASTEXITCODE -ne 0) { throw "Core handle snapshot failed: $name" }
}

function Find-SettingsTarget($Core, [string]$Mode) {
    if ($Core.HasExited) { throw "Test Core exited ($($Core.ExitCode))." }
    $native = [SettingsResourceProbe]::FindWindow($Core.Id, $false, 'NskrySettings', $null)
    if ($Mode -eq 'Win32') {
        if ($native -ne [IntPtr]::Zero -and [SettingsResourceProbe]::GetDlgItem($native, 100) -ne [IntPtr]::Zero) {
            return [pscustomobject]@{ Window = $native; SettingsPid = 0 }
        }
        return
    }
    if ($native -ne [IntPtr]::Zero) { throw 'WinUI fell back to Win32.' }
    foreach ($entry in [SettingsResourceProbe]::Descendants($Core.Id, [SettingsResourceProbe]::Snapshot())) {
        if ($entry.Name -ne 'Nscry.Settings.exe') { continue }
        $window = [SettingsResourceProbe]::FindWindow($entry.Pid, $false, $null, 'Nscry Settings (Preview)')
        if ($window -ne [IntPtr]::Zero) { return [pscustomobject]@{ Window = $window; SettingsPid = $entry.Pid } }
    }
}

function Set-OpenTimes($Target, $Clock, $RequestUtc) {
    $Target | Add-Member -NotePropertyName ReadyMs -NotePropertyValue $Clock.Elapsed.TotalMilliseconds
    $Target | Add-Member -NotePropertyName OpenRequestUtc -NotePropertyValue $RequestUtc
    $interactive = if ($MeasureInteractiveReady) {
        $root = if ($Target.SettingsPid) { [Windows.Automation.AutomationElement]::FromHandle($Target.Window) }
        [void](Wait-For {
            if (!$Target.SettingsPid) {
                $viewport = [SettingsResourceProbe]::GetDlgItem($Target.Window, 131)
                $page = [SettingsResourceProbe]::GetDlgItem($viewport, 132)
                $control = [SettingsResourceProbe]::GetDlgItem($page, 102)
                return [SettingsResourceProbe]::IsUncheckedButtonReady($control)
            }
            $toggle = By-Id $root 'notifications'
            if (!$toggle) { return }
            try {
                $current = $toggle.Current
                $current.IsEnabled -and !$current.IsOffscreen -and
                    $toggle.GetCurrentPattern([Windows.Automation.TogglePattern]::Pattern).Current.ToggleState -eq
                    [Windows.Automation.ToggleState]::Off
            } catch [Windows.Automation.ElementNotAvailableException], [Runtime.InteropServices.COMException] {}
        } 'visible and enabled General notifications control showing the saved Off value')
        [Math]::Round($Clock.Elapsed.TotalMilliseconds, 3)
    }
    $Target | Add-Member -NotePropertyName InteractiveMs -NotePropertyValue $interactive
    $Target
}

function Open-Settings($Core, [IntPtr]$MainWindow, $Context) {
    $anchor = [IntPtr]((150 -shl 16) -bor 150)
    $requestUtc = [DateTime]::UtcNow.ToString('o')
    $clock = [Diagnostics.Stopwatch]::StartNew()
    if ($FixtureOpenCommand) {
        if (![SettingsResourceProbe]::PostMessage($MainWindow, 0x86f0, [IntPtr]0x4e534b, [IntPtr]::Zero)) {
            throw 'Could not ask the fixture to dispatch core.settings.'
        }
        $target = Wait-For { Find-SettingsTarget $Core $Context.Mode } 'fixture settings window'
        return Set-OpenTimes $target $clock $requestUtc
    }
    $problem = ''
    foreach ($attempt in 1..6) {
        $target = Find-SettingsTarget $Core $Context.Mode
        if (!$target) {
            if (![SettingsResourceProbe]::PostMessage($MainWindow, 0x401, $anchor, [IntPtr]0x7b)) {
                throw 'Could not open the test Core tray menu.'
            }
            try {
                $menu = Wait-For {
                    [SettingsResourceProbe]::FindWindow($Core.Id, $false, '#32768', $null)
                } 'tray menu' 1000
                Save-HandleInventory $Context 'tray_before_selection'
                if (![SettingsResourceProbe]::InvokeSettings($menu)) { throw 'Tray Settings item was unavailable.' }
                $target = Wait-For { Find-SettingsTarget $Core $Context.Mode } "$($Context.Mode) settings ready" 5500
            } catch {
                $problem = $_.Exception.Message
                $target = Find-SettingsTarget $Core $Context.Mode
            }
        }
        Write-Rows ([pscustomobject]@{
            Mode = $Context.Mode; Batch = $Context.Batch; Round = $Context.Round
            Attempt = $attempt; Opened = [bool]$target; Problem = $problem
        }) 'open_attempts.csv'
        if ($target) {
            return Set-OpenTimes $target $clock $requestUtc
        }
        [void][SettingsResourceProbe]::PostMessage($MainWindow, 0x1f, [IntPtr]::Zero, [IntPtr]::Zero)
        Start-Sleep -Milliseconds 200
    }
    $windows = [SettingsResourceProbe]::DescribeWindows($Core.Id)
    throw "$problem Core windows: [$windows]."
}

$nativeTitles = @{ General = 'General'; Appearance = 'Window effects'; Hotkeys = 'Hotkeys'; Plugins = 'Plugins' }
$nativeTabs = @{ General = 0; Appearance = 4; Hotkeys = 1; Plugins = 2 }
$previewReady = @{ General = 'notifications'; Appearance = 'shadowEnabled'; Hotkeys = 'core.capture'; Plugins = 'PluginListReady' }

function Select-SettingsPage($View, [string]$Mode, [string]$Page) {
    $watch = [Diagnostics.Stopwatch]::StartNew()
    if ($Mode -eq 'WinUI') {
        $button = Wait-For { By-Id $View.Root "Nav$Page" } "$Page navigation button"
        ( $button.GetCurrentPattern([Windows.Automation.InvokePattern]::Pattern) ).Invoke()
        [void](Wait-For { (By-Id $View.Root "Page$Page") -and (By-Id $View.Root $previewReady[$Page]) } "$Page ready")
    } else {
        $tab = [SettingsResourceProbe]::GetDlgItem($View.Window, 100)
        [SettingsResourceProbe]::ClickTab($tab, $nativeTabs[$Page], $nativeTitles[$Page])
        $scroll = [SettingsResourceProbe]::GetDlgItem($View.Window, 131)
        $content = [SettingsResourceProbe]::GetDlgItem($scroll, 132)
        $ready = switch ($Page) {
            Hotkeys { [SettingsResourceProbe]::VisibleDescendant($View.Window, 'NskryInputPage') }
            General { [SettingsResourceProbe]::GetDlgItem($content, 101) }
            Appearance { [SettingsResourceProbe]::GetDlgItem($content, 140) }
            Plugins { [SettingsResourceProbe]::GetDlgItem($content, 120) }
        }
        if ($ready -eq [IntPtr]::Zero -or ![SettingsResourceProbe]::IsWindowVisible($ready)) {
            throw "Native tab did not open: $Page"
        }
    }
    [Math]::Round($watch.Elapsed.TotalMilliseconds, 3)
}

function Scroll-Hotkeys($View, [string]$Mode) {
    if ($Mode -eq 'Win32') {
        $pane = [SettingsResourceProbe]::VisibleDescendant($View.Window, 'NskryInputPage')
        $before = [SettingsResourceProbe]::ScrollPosition($pane)
        [SettingsResourceProbe]::ScrollPage($pane, $true)
        Start-Sleep -Milliseconds 150
        $down = [SettingsResourceProbe]::ScrollPosition($pane)
        [SettingsResourceProbe]::ScrollPage($pane, $false)
        Start-Sleep -Milliseconds 150
        $up = [SettingsResourceProbe]::ScrollPosition($pane)
    } else {
        $condition = [Windows.Automation.PropertyCondition]::new(
            [Windows.Automation.AutomationElement]::IsScrollPatternAvailableProperty, $true)
        $panes = $View.Root.FindAll([Windows.Automation.TreeScope]::Descendants, $condition)
        $scroll = $null
        foreach ($pane in $panes) {
            $candidate = $pane.GetCurrentPattern([Windows.Automation.ScrollPattern]::Pattern)
            if ($candidate.Current.VerticallyScrollable -and (By-Id $pane 'core.capture')) {
                $scroll = $candidate
                break
            }
        }
        if (!$scroll) { throw 'WinUI hotkey scroll provider is unavailable.' }
        $before = $scroll.Current.VerticalScrollPercent
        $scroll.Scroll([Windows.Automation.ScrollAmount]::NoAmount, [Windows.Automation.ScrollAmount]::LargeIncrement)
        $down = Wait-For { $p = $scroll.Current.VerticalScrollPercent; if ($p -gt $before) { $p } } 'WinUI to scroll down'
        Start-Sleep -Milliseconds 150
        $scroll.Scroll([Windows.Automation.ScrollAmount]::NoAmount, [Windows.Automation.ScrollAmount]::LargeDecrement)
        [void](Wait-For { $scroll.Current.VerticalScrollPercent -lt $down } 'WinUI to scroll up')
        $up = $scroll.Current.VerticalScrollPercent
        Start-Sleep -Milliseconds 150
    }
    if ($down -le $before -or $up -ge $down) { throw "Scrolling did not move in both directions: $before, $down, $up" }
    [pscustomobject]@{ Before = $before; Down = $down; Up = $up }
}

function Write-Rows($Rows, [string]$File) {
    @($Rows) | Export-Csv -Append -NoTypeInformation -Encoding utf8 -LiteralPath (Join-Path $output $File)
}

function Write-ProgressLine([string]$Message) {
    $line = "$(Get-Date -Format o) $Message"
    Add-Content -Encoding utf8 -LiteralPath (Join-Path $output 'progress.log') -Value $line
    Write-Output $line
}

function Format-Samples($Samples, $Context, [string]$Stage, $TargetMs, $ActualMs, [int]$Tick = 0) {
    $noSettings = $true
    $noOther = $true
    foreach ($sample in $Samples) {
        $role = if ($sample.Pid -eq $Context.Core) { 'Core' } elseif ($sample.Name -eq 'Nscry.Settings.exe') {
            $noSettings = $false
            'Settings'
        } else {
            $noOther = $false
            'Descendant'
        }
        [pscustomobject]@{
            UTC = $sample.Utc; Mode = $Context.Mode; Batch = $Context.Batch; Round = $Context.Round; Stage = $Stage
            TargetMs = $TargetMs; ActualMs = $ActualMs; Tick = $Tick; Role = $role
            PID = $sample.Pid; ParentPID = $sample.ParentPid; Created = $sample.CreationFileTime; Name = $sample.Name
            State = $sample.State; PrivateWS = $sample.PrivateWorkingSet; WorkingSet = $sample.WorkingSet
            PrivateCommit = $sample.PrivateCommit; Gdi = $sample.Gdi; User = $sample.User; Handles = $sample.Handles
            Threads = $sample.Threads; CpuTime100ns = $sample.CpuTime100ns
        }
    }
    foreach ($role in 'Settings', 'Descendant') {
        if (($role -eq 'Settings' -and !$noSettings) -or ($role -eq 'Descendant' -and !$noOther)) { continue }
        [pscustomobject]@{
            UTC = [DateTime]::UtcNow.ToString('o'); Mode = $Context.Mode; Batch = $Context.Batch; Round = $Context.Round
            Stage = $Stage; TargetMs = $TargetMs; ActualMs = $ActualMs; Tick = $Tick; Role = $role
            PID = ''; ParentPID = ''; Created = ''; Name = ''; State = 'absent'
            PrivateWS = ''; WorkingSet = ''; PrivateCommit = ''; Gdi = ''; User = ''; Handles = ''
            Threads = ''; CpuTime100ns = ''
        }
    }
}

function Save-Point($Collector, $Context, [string]$Stage, $TargetMs = '', $Clock = $null) {
    if ($Clock) { Wait-Until $Clock $TargetMs }
    $actual = if ($Clock) { [Math]::Round($Clock.Elapsed.TotalMilliseconds, 3) } else { '' }
    Write-Rows (Format-Samples $Collector.Collect() $Context $Stage $TargetMs $actual) 'samples.csv'
}

function Close-Settings($View, $Collector, $Context) {
    $watch = if ($View.SettingsPid) { [SettingsResourceProbe+ProcessWatch]::new($View.SettingsPid) }
    $since = [Diagnostics.Stopwatch]::StartNew()
    $exit = $null
    $outcome = 'window_closed'
    $code = ''
    $closeMs = ''
    try {
        if (![SettingsResourceProbe]::PostMessage($View.Window, 0x10, [IntPtr]::Zero, [IntPtr]::Zero)) {
            throw 'Could not request Settings close.'
        }
        $closeSeconds = if ($Context.Round -in $CloseThirtySecondRounds) { 30 } else { $CloseSampleSeconds }
        foreach ($targetMs in (1000, 5000, 30000 | Where-Object { $_ -le $closeSeconds * 1000 })) {
            if ($watch -and !$exit) {
                $remaining = [Math]::Max(0, [Math]::Floor($targetMs - $since.Elapsed.TotalMilliseconds - 5))
                $exit = $watch.Wait($since, $remaining)
                if ($exit) {
                    $code = '0x{0:X8}' -f $exit.Code
                    $closeMs = [Math]::Round($exit.Milliseconds, 3)
                    if ($exit.Code -eq 0) { $outcome = 'normal_exit' }
                    else { $outcome = 'abnormal_exit' }
                }
            } elseif (!$watch -and $closeMs -eq '') {
                while ([SettingsResourceProbe]::IsWindow($View.Window) -and $since.ElapsedMilliseconds -lt $targetMs - 5) {
                    Start-Sleep -Milliseconds 5
                }
                if (![SettingsResourceProbe]::IsWindow($View.Window)) {
                    $closeMs = [Math]::Round($since.Elapsed.TotalMilliseconds, 3)
                }
            }
            $stage = "post_{0}s" -f ($targetMs / 1000)
            Save-Point $Collector $Context $stage $targetMs $since
            if ($targetMs -ne 1000) { Save-HandleInventory $Context $stage }
            if ($targetMs -eq 5000 -and $watch -and !$exit) {
                # Cleanup only the exact child opened by this run, after preserving the 5 s observation.
                $child = Get-Process -Id $View.SettingsPid -ErrorAction SilentlyContinue
                if ($child) {
                    try { $child.Kill() } finally { $child.Dispose() }
                    $outcome = 'timeout_terminated'
                    $exit = $watch.Wait($since, 500)
                    if ($exit) {
                        $code = '0x{0:X8}' -f $exit.Code
                        $closeMs = [Math]::Round($exit.Milliseconds, 3)
                    }
                }
            }
        }
        if ($watch -and !$exit) {
            throw 'Settings did not exit within the requested sampling window.'
        }
        if (!$watch -and $closeMs -eq '') { $outcome = 'window_timeout' }
        [pscustomobject]@{
            Mode = $Context.Mode; Batch = $Context.Batch; Round = $Context.Round; CorePID = $Context.Core
            SettingsPID = $View.SettingsPid; OpenMs = [Math]::Round($View.ReadyMs, 3)
            InteractiveMs = $View.InteractiveMs
            OpenRequestUtc = $View.OpenRequestUtc
            CloseMs = $closeMs; Outcome = $outcome; ExitCode = $code
        }
    } finally { if ($watch) { $watch.Dispose() } }
}

function Save-GpuCounters($Samples, [string]$Stage, [int]$TargetMs) {
    $paths = '\GPU Engine(*)\Utilization Percentage',
        '\GPU Process Memory(*)\Dedicated Usage', '\GPU Process Memory(*)\Shared Usage'
    try {
        $reading = Get-Counter -Counter $paths -ErrorAction Stop
    } catch {
        Write-Rows ([pscustomobject]@{ TargetMs = $TargetMs; Stage = $Stage; Pid = ''; Counter = '';
            Instance = ''; Value = ''; State = 'unavailable'; Detail = $_.Exception.Message }) 'gpu.csv'
        return
    }
    foreach ($process in $Samples) {
        $instances = @($reading.CounterSamples | Where-Object { $_.InstanceName -like "pid_$($process.Pid)_*" })
        if (!$instances) {
            Write-Rows ([pscustomobject]@{ TargetMs = $TargetMs; Stage = $Stage; Pid = $process.Pid;
                Counter = ''; Instance = ''; Value = ''; State = 'no_instance'; Detail = '' }) 'gpu.csv'
            continue
        }
        foreach ($counter in $instances) {
            Write-Rows ([pscustomobject]@{ TargetMs = $TargetMs; Stage = $Stage; Pid = $process.Pid;
                Counter = $counter.Path; Instance = $counter.InstanceName; Value = $counter.CookedValue;
                State = if ($counter.Status -in 0, 1) { 'observed' } else { 'invalid' }; Detail = $counter.Status }) 'gpu.csv'
        }
    }
}

function Get-SettingsIdleStage($View) {
    if ([SettingsResourceProbe]::IsIconic($View.Window)) { 'minimized' }
    elseif ([SettingsResourceProbe]::GetForegroundWindow() -eq $View.Window) { 'idle_focused' }
    else { 'idle_unfocused' }
}

function Write-IdleWindow($Context, $SettingsPid, $Stage, $StartUtc) {
    Write-Rows ([pscustomobject]@{
        Stage = $Stage; StartUtc = $StartUtc; EndUtc = [DateTime]::UtcNow.ToString('o')
        CorePID = $Context.Core; SettingsPID = $SettingsPid
    }) 'idle-windows.csv'
}

function Save-TestHotkey($View, [string]$ConfigPath, [int]$Cycle) {
    $clock = [Diagnostics.Stopwatch]::StartNew()
    $before = Get-Content -Raw -LiteralPath $ConfigPath | ConvertFrom-Json
    $original = if ($before.hotkeys.'core.undo') { $before.hotkeys.'core.undo' } else { 'Ctrl+Z' }
    $shortcut = if ($original -eq 'Ctrl+Shift+Z') { 'Ctrl+Z' } else { 'Ctrl+Shift+Z' }
    $step = 'hotkey editor showing current persisted value'
    $edited = $false
    $invoked = $false
    $saved = $false
    $failure = ''
    try {
        $editor = Wait-For {
            $field = By-Id $View.Root 'core.undo'
            if ($field -and $field.Current.IsEnabled -and
                $field.GetCurrentPattern([Windows.Automation.ValuePattern]::Pattern).Current.Value -eq $original) { $field }
        } $step
        $editor.GetCurrentPattern([Windows.Automation.ValuePattern]::Pattern).SetValue($shortcut)
        $step = 'edited hotkey value'
        [void](Wait-For {
            $current = By-Id $View.Root 'core.undo'
            $current -and $current.GetCurrentPattern([Windows.Automation.ValuePattern]::Pattern).Current.Value -eq $shortcut
        } $step)
        $edited = $true
        $step = 'enabled Apply action'
        $apply = Wait-For {
            $button = By-Id $View.Root 'ApplySettings'
            if ($button -and $button.Current.IsEnabled) { $button }
        } $step
        $previousStatus = By-Id $View.Root 'SettingsStatus'
        $previousFeedback = if ($previousStatus) { $previousStatus.Current.Name }
        $applyId = $apply.GetRuntimeId() -join ','
        $apply.GetCurrentPattern([Windows.Automation.InvokePattern]::Pattern).Invoke()
        $invoked = $true
        $step = 'completed Apply'
        # Poll the UI instead of opening settings.json while Core is replacing it.
        [void](Wait-For {
            $status = By-Id $View.Root 'SettingsStatus'
            $message = if ($status) { $status.Current.Name }
            if ($message -and $message -notin @('Working…', '处理中…')) {
                if ($message -ne $previousFeedback) {
                    if ($message -like 'Unable to save settings.json*') { throw $message }
                    return $true
                }
                # A repeated save can reuse the same status. Successful Apply rebuilds the button.
                $button = By-Id $View.Root 'ApplySettings'
                if ($button -and ($button.GetRuntimeId() -join ',') -ne $applyId) { return $true }
            }
        } $step)
        $step = 'persisted test hotkey'
        $current = Get-Content -Raw -LiteralPath $ConfigPath | ConvertFrom-Json
        if ([string]$current.hotkeys.'core.undo' -ne $shortcut) {
            throw "Apply completed but settings.json does not contain $shortcut."
        }
        $saved = $true
    } catch {
        $failure = $_.Exception.Message
        throw
    } finally {
        $feedback = try { $status = By-Id $View.Root 'SettingsStatus'; if ($status) { $status.Current.Name } } catch {}
        $actual = try { (Get-Content -Raw -LiteralPath $ConfigPath | ConvertFrom-Json).hotkeys.'core.undo' } catch {}
        Write-Rows ([pscustomobject]@{
            Cycle = $Cycle; Before = $original; Requested = $shortcut; Persisted = $actual
            EditObserved = $edited; ApplyInvoked = $invoked; Saved = $saved; LastStep = $step
            SettingsStatus = $feedback; Error = $failure; ElapsedMs = [Math]::Round($clock.Elapsed.TotalMilliseconds, 3)
        }) 'hotkey-saves.csv'
    }
}

function Set-SettingsMinimized($View, [bool]$Minimized) {
    [void][SettingsResourceProbe]::ShowWindowAsync($View.Window, $(if ($Minimized) { 6 } else { 9 }))
    [void](Wait-For { [SettingsResourceProbe]::IsIconic($View.Window) -eq $Minimized } 'requested window state')
}

function Measure-LongSession($View, $Collector, $Context, [string]$ProfilePath) {
    if ($IdleComparisonState) {
        $expectedStage = switch ($IdleComparisonState) {
            Focused { 'idle_focused' }
            Unfocused {
                [void][SettingsResourceProbe]::SetForegroundWindow([SettingsResourceProbe]::GetShellWindow())
                'idle_unfocused'
            }
            Minimized {
                [void][SettingsResourceProbe]::ShowWindowAsync($View.Window, 6)
                'minimized'
            }
        }
        [void](Wait-For { (Get-SettingsIdleStage $View) -eq $expectedStage } "Settings state $expectedStage")
        Start-Sleep -Seconds 3
    }
    $idleStartUtc = [DateTime]::UtcNow.ToString('o')
    $clock = [Diagnostics.Stopwatch]::StartNew()
    $configPath = Join-Path $ProfilePath 'Nskry/config/settings.json'
    if ($LongSessionWorkload -eq 'Save') {
        [void](Select-SettingsPage $View 'WinUI' 'Hotkeys')
    }
    for ($second = 0; $second -lt $LongSessionSeconds; $second += 5) {
        $targetMs = $second * 1000
        Wait-Until $clock $targetMs
        if (![SettingsResourceProbe]::IsWindow($View.Window)) { throw 'The long-session Settings window exited early.' }
        $phase = $second % 120
        $phase = switch ($LongSessionWorkload) {
            Mixed { $phase }
            Idle { 0 }
            Navigation { if ($phase -in 30, 40, 55, 65) { $phase } else { 0 } }
            Save { if ($phase -eq 45) { $phase } else { 0 } }
        }
        $actionStart = if ($phase -in 30, 40, 45, 55, 65, 75, 95) { $collector.Collect() }
        $actionClock = if ($actionStart) { [Diagnostics.Stopwatch]::StartNew() }
        switch ($phase) {
            30 {
                [void](Select-SettingsPage $View 'WinUI' 'Appearance')
                $stage = 'appearance'
            }
            40 {
                [void](Select-SettingsPage $View 'WinUI' 'Hotkeys')
                [void](Scroll-Hotkeys $View 'WinUI')
                $stage = 'hotkeys_scroll'
            }
            45 {
                Save-TestHotkey $View $configPath (1 + [int][Math]::Floor($second / 120))
                $stage = 'hotkeys_saved'
            }
            55 {
                [void](Select-SettingsPage $View 'WinUI' 'Plugins')
                $stage = 'plugin_details'
            }
            65 {
                [void](Select-SettingsPage $View 'WinUI' 'General')
                $stage = 'general'
            }
            75 {
                Set-SettingsMinimized $View $true
                $stage = 'minimized'
            }
            95 {
                Set-SettingsMinimized $View $false
                $stage = 'restored'
            }
            default {
                $stage = Get-SettingsIdleStage $View
                if ($IdleComparisonState -and $stage -ne $expectedStage) {
                    throw "Settings state changed from $expectedStage to $stage."
                }
            }
        }
        $samples = $Collector.Collect()
        if ($actionClock) {
            $elapsed = $actionClock.Elapsed.TotalMilliseconds
            foreach ($process in $samples) {
                $before = $actionStart | Where-Object { $_.Pid -eq $process.Pid -and
                    $_.CreationFileTime -eq $process.CreationFileTime } | Select-Object -First 1
                if ($before -and $before.State -eq 'alive' -and $process.State -eq 'alive') {
                    Write-Rows ([pscustomobject]@{ TargetMs = $targetMs; Stage = $stage; PID = $process.Pid
                        Role = if ($process.Pid -eq $Context.Core) { 'Core' }
                            elseif ($process.Pid -eq $View.SettingsPid) { 'Settings' } else { 'Descendant' }
                        ElapsedMs = $elapsed; CpuTime100ns = $process.CpuTime100ns - $before.CpuTime100ns }) 'long-actions-cpu.csv'
                }
            }
        }
        Write-Rows (Format-Samples $samples $Context $stage $targetMs $clock.ElapsedMilliseconds) 'long-session.csv'
        if ($LongSessionRegionInventory -and $second -in 0, 240, 480, ($LongSessionSeconds - 120)) {
            $path = Join-Path $output "settings-va-$second.csv"
            & $inventory $View.SettingsPid --regions > $path
            if ($LASTEXITCODE -ne 0) { throw "Settings address-space snapshot failed: $path" }
        }
        if ($GpuCounters) { Save-GpuCounters $samples $stage $targetMs }
        if ($second -and $second % 300 -eq 0) { Write-ProgressLine "long session $second / $LongSessionSeconds seconds" }
    }
    Wait-Until $clock ($LongSessionSeconds * 1000)
    if ($IdleComparisonState) {
        if ((Get-SettingsIdleStage $View) -ne $expectedStage -or ![SettingsResourceProbe]::IsWindow($View.Window)) {
            throw 'Settings did not reach the end of the comparison in the requested state.'
        }
        Write-IdleWindow $Context $View.SettingsPid $expectedStage $idleStartUtc
    }
    if ([SettingsResourceProbe]::IsIconic($View.Window)) {
        [void][SettingsResourceProbe]::ShowWindowAsync($View.Window, 9)
    }
}

function Measure-CoreIdle($Collector, $Context, [string]$Stage) {
    $startUtc = [DateTime]::UtcNow.ToString('o')
    $clock = [Diagnostics.Stopwatch]::StartNew()
    $step = if ($IdleComparisonState) { 5 } else { 1 }
    $lastSecond = if ($IdleComparisonState) { $BaselineSeconds - 1 } else { $BaselineSeconds }
    for ($second = 0; $second -le $lastSecond; $second += $step) {
        Save-Point $Collector $Context $Stage ($second * 1000) $clock
    }
    if ($IdleComparisonState) {
        Wait-Until $clock ($BaselineSeconds * 1000)
        Write-IdleWindow $Context 0 $Stage $startUtc
    }
}

function Measure-Batch([string]$Mode, [int]$Batch, [bool]$NavigationOnly) {
    $core = $null
    $main = [IntPtr]::Zero
    try {
        $profilePath = New-Profile $Batch
        $core = Start-Core $Mode $profilePath
        $main = Wait-For {
            if ($core.HasExited) { throw "Test Core exited during startup ($($core.ExitCode))." }
            [SettingsResourceProbe]::FindWindow($core.Id, $true, 'NskryMain', $null)
        } 'Core message window'
        $collector = [SettingsResourceProbe+Collector]::new($core.Id)
        $context = @{ Mode = $Mode; Batch = $Batch; Round = 0; Core = $core.Id }
        Write-ProgressLine "batch $Batch $Mode Core PID $($core.Id)"
        Start-Sleep -Seconds 3
        if (!$NavigationOnly -and !$IdleSettingsFirst) {
            Measure-CoreIdle $collector $context 'idle_baseline'
        }
        for ($round = 1; $round -le $(if ($NavigationOnly -or $LongSessionSeconds -or $HotkeySaveSmokeRounds) { 1 } else { $RoundsPerBatch }); $round++) {
            $context.Round = $round
            # Three local observations plus the uninterrupted batch baseline.
            $before = [Diagnostics.Stopwatch]::StartNew()
            foreach ($ms in 0, 500, 1000) { Save-Point $collector $context 'pre_open' $ms $before }
            Save-HandleInventory $context 'pre_open'
            $view = Open-Settings $core $main $context
            $stable = [Diagnostics.Stopwatch]::StartNew()
            $view | Add-Member -NotePropertyName Root -NotePropertyValue ([Windows.Automation.AutomationElement]::FromHandle($view.Window))
            foreach ($ms in 1000, 1500, 2000) { Save-Point $collector $context 'open_steady' $ms $stable }
            Save-HandleInventory $context 'open_steady'
            if ($LongSessionSeconds) {
                Measure-LongSession $view $collector $context $profilePath
            } elseif ($HotkeySaveSmokeRounds) {
                for ($iteration = 1; $iteration -le $HotkeySaveSmokeRounds; $iteration++) {
                    [void](Select-SettingsPage $view 'WinUI' 'Appearance')
                    [void](Select-SettingsPage $view 'WinUI' 'Hotkeys')
                    [void](Scroll-Hotkeys $view 'WinUI')
                    Save-TestHotkey $view (Join-Path $profilePath 'Nskry/config/settings.json') $iteration
                    [void](Select-SettingsPage $view 'WinUI' 'Plugins')
                    [void](Select-SettingsPage $view 'WinUI' 'General')
                    Set-SettingsMinimized $view $true
                    Set-SettingsMinimized $view $false
                    Write-ProgressLine "hotkey save smoke $iteration / $HotkeySaveSmokeRounds"
                }
            } elseif ($NavigationOnly) {
                for ($loop = 1; $loop -le $FourPageLoops; $loop++) {
                    foreach ($page in 'Appearance', 'Hotkeys', 'Plugins', 'General') {
                        $elapsed = Select-SettingsPage $view $Mode $page
                        Start-Sleep -Milliseconds 150
                        Write-Rows (Format-Samples $collector.Collect() $context $page '' $elapsed $loop) 'four-page.csv'
                        if ($NavigationHandleInventory -and ($loop -eq 1 -or $loop -eq $FourPageLoops)) {
                            $name = "settings-handles-loop-$loop-$page.csv"
                            & $inventory $view.SettingsPid > (Join-Path $output $name)
                            if ($LASTEXITCODE -ne 0) { throw "Settings handle snapshot failed: $name" }
                        }
                    }
                }
            } else {
                $sampler = [SettingsResourceProbe+OperationSampler]::new($collector, 100)
                try {
                    foreach ($page in 'Appearance', 'Hotkeys', 'Plugins', 'General') {
                        $elapsed = Select-SettingsPage $view $Mode $page
                        $scroll = if ($page -eq 'Hotkeys') { Scroll-Hotkeys $view $Mode }
                        else { $null }
                        Write-Rows ([pscustomobject]@{
                            Mode = $Mode; Batch = $Batch; Round = $round; Page = $page; NavMs = $elapsed
                            ScrollBefore = $scroll.Before; ScrollDown = $scroll.Down; ScrollUp = $scroll.Up
                        }) 'actions.csv'
                        Start-Sleep -Milliseconds 250
                    }
                } finally {
                    $groups = $sampler.Finish()
                    $sampler.Dispose()
                    $points = for ($tick = 0; $tick -lt $groups.Count; $tick++) {
                        Format-Samples $groups[$tick] $context 'operation' ($tick * 100) '' $tick
                    }
                    Write-Rows $points 'samples.csv'
                }
            }
            $closure = Close-Settings $view $collector $context
            Write-Rows $closure 'rounds.csv'
            Write-ProgressLine "batch $Batch $Mode round $round $($closure.Outcome) $($closure.CloseMs) ms"
            if ($closure.Outcome -eq 'window_timeout') { throw 'Win32 Settings did not close; inspect the saved observations.' }
            if ($IdleAfterClose) {
                if ($closure.Outcome -ne 'normal_exit') { throw 'The final Core-only window requires a normal Settings exit.' }
                Measure-CoreIdle $collector $context 'idle_after_close'
            }
        }
    } catch {
        @{ Batch = $Batch; Mode = $Mode; Error = $_.Exception.Message; Stack = $_.ScriptStackTrace } |
            ConvertTo-Json | Set-Content -LiteralPath (Join-Path $output 'failure.json') -Encoding utf8
        throw
    } finally { if ($core) { Stop-Core $core $main } }
}

$order = $BatchOrder.Split('-')
for ($batch = $FirstBatch; $batch -le $order.Count; $batch++) {
    Measure-Batch $order[$batch - 1] $batch $false
}
if ($FourPageLoops) {
    Measure-Batch 'WinUI' ($order.Count + 1) $true
}
