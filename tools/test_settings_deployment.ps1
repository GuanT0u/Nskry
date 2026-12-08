# Run from an interactive Windows VM using PowerShell 7 x64.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Installer,
    [Parameter(Mandatory)][string]$OutputDirectory,
    [string]$BaselineInstaller,
    [switch]$SkipDesktopChecks,
    [switch]$UsePreviewFallbackForNative
)

$ErrorActionPreference = 'Stop'
if ($PSVersionTable.PSVersion.Major -lt 7 -or ![Environment]::Is64BitProcess) { throw 'Use PowerShell 7 x64.' }
$appId = '{40ECBBFC-9FA7-4244-A481-0BDEA535E373}_is1'
foreach ($root in 'HKCU:', 'HKLM:', 'HKLM:\Software\WOW6432Node') {
    $key = if ($root -like '*WOW6432Node') { "$root\Microsoft\Windows\CurrentVersion\Uninstall\$appId" }
           else { "$root\Software\Microsoft\Windows\CurrentVersion\Uninstall\$appId" }
    if (Test-Path -LiteralPath $key) { throw 'Use a disposable Windows profile or VM with no installed Nscry.' }
}
if (!$SkipDesktopChecks -and (Get-Process Nscry,Nscry.Settings,Nskry,Nskry.Settings -ErrorAction SilentlyContinue)) {
    throw 'Exit any running Nscry before testing the desktop entries.'
}
$setup = (Resolve-Path -LiteralPath $Installer).Path
$baseline = if ($BaselineInstaller) { (Resolve-Path -LiteralPath $BaselineInstaller).Path }
$output = [IO.Path]::GetFullPath($OutputDirectory)
if (Test-Path -LiteralPath $output) { throw "Use a new output directory: $output" }
[void](New-Item -ItemType Directory -Path $output)
$directory = Join-Path $output 'installed'
$profile = Join-Path $output 'profile'
$file = Join-Path $profile 'Nskry/config/settings.json'
$previewDirectory = Join-Path $directory 'settings-poc'
$previewExe = Join-Path $previewDirectory 'Nscry.Settings.exe'
$programs = [Environment]::GetFolderPath('Programs')
$previewLinks = @('Nscry Settings (Preview).lnk', 'Nscry 设置（预览）.lnk') | ForEach-Object { Join-Path $programs "Nscry/$_" }
if ($previewLinks | Where-Object { Test-Path -LiteralPath $_ }) { throw 'Use a Windows profile without existing Nscry preview shortcuts.' }
[void](New-Item -ItemType Directory -Path (Split-Path -Parent $file))
@'
{"general":{"run_at_startup":false,"show_startup_hint":false,"notifications":false,"language":"en"},"hotkeys":{"core.capture":"","core.exit":"","core.monitor":""}}
'@ | Set-Content -LiteralPath $file
Add-Type -Path (Join-Path $PSScriptRoot 'settings_resource_probe.cs')

function Wait-Window([scriptblock]$Probe, [string]$Label) {
    $clock = [Diagnostics.Stopwatch]::StartNew()
    while ($clock.ElapsedMilliseconds -lt 12000) {
        $window = & $Probe
        if ($window -and $window -ne [IntPtr]::Zero) { return $window }
        Start-Sleep -Milliseconds 50
    }
    throw "Timed out waiting for $Label."
}

function Invoke-Installer([string]$Path, [string]$Label, [string[]]$Selection = @(), [switch]$Remove) {
    $log = Join-Path $output "$Label.log"
    $installerArguments = @('/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART',"/LOG=$log")
    if (!$Remove) { $installerArguments += @("/DIR=$directory", '/TASKS=') + $Selection }
    $info = [Diagnostics.ProcessStartInfo]::new($Path)
    $info.UseShellExecute = $false
    $info.Environment['LOCALAPPDATA'] = $profile
    foreach ($argument in $installerArguments) { $info.ArgumentList.Add($argument) }
    $process = [Diagnostics.Process]::Start($info)
    $process.WaitForExit()
    Write-Host "$Label exit code $($process.ExitCode)"
    if ($process.ExitCode -ne 0) { throw "$Label failed. See $log" }
}

function Check-PreviewInstallation([bool]$Selected) {
    if (!(Test-Path -LiteralPath (Join-Path $directory 'Nscry.exe'))) { throw 'Core is missing.' }
    if (!$Selected) {
        if ((Test-Path -LiteralPath $previewDirectory) -or ($previewLinks | Where-Object { Test-Path -LiteralPath $_ })) {
            throw 'An unselected preview left files or shortcuts.'
        }
        Write-Host 'Unselected preview has no files or Start menu entry.'
        return
    }
    if (!(Test-Path -LiteralPath $previewExe) -or !(Test-Path -LiteralPath $previewLinks[1]) -or
        (Test-Path -LiteralPath $previewLinks[0])) { throw 'Preview payload or the localized shortcut is incorrect.' }
    $link = (New-Object -ComObject WScript.Shell).CreateShortcut($previewLinks[1])
    if ($link.TargetPath -ne (Join-Path $directory 'Nscry.exe') -or $link.Arguments -ne '--settings-poc --open-settings') {
        throw 'Preview shortcut points to the wrong entry point.'
    }
    Write-Host 'Selected preview installed the payload and the Chinese Start menu entry.'
    return $link
}

function Invoke-Settings([string]$Mode, $Shortcut, [switch]$AlreadyRunning, [switch]$NativeOpen) {
    if ($SkipDesktopChecks) { return }
    $target = if ($Shortcut) { $Shortcut.TargetPath } else { Join-Path $directory 'Nscry.exe' }
    $info = [Diagnostics.ProcessStartInfo]::new($target)
    $info.UseShellExecute = $false
    $info.Environment['LOCALAPPDATA'] = $profile
    if ($Shortcut -and !$AlreadyRunning) { $info.Arguments = $Shortcut.Arguments }
    $core = [Diagnostics.Process]::Start($info)
    $main = [IntPtr]::Zero
    try {
        $main = Wait-Window {
            if ($core.HasExited) { throw "Core exited with code $($core.ExitCode)." }
            [SettingsResourceProbe]::FindWindow($core.Id, $true, 'NskryMain', $null)
        } 'Core message window'
        if ((!$Shortcut -or $NativeOpen) -and $UsePreviewFallbackForNative) {
            $temporarilyHidden = $previewExe + '.hidden-to-open-native'
            $hasPreview = Test-Path -LiteralPath $previewExe
            if ($hasPreview) { Move-Item -LiteralPath $previewExe -Destination $temporarilyHidden }
            try {
                $info.Arguments = '--settings-poc --open-settings'
                $launcher = [Diagnostics.Process]::Start($info)
                try {
                    if (!$launcher.WaitForExit(5000) -or $launcher.ExitCode -ne 0) {
                        throw 'Could not request Settings from the running Core.'
                    }
                } finally { $launcher.Dispose() }
                [void](Wait-Window { [SettingsResourceProbe]::FindWindow($core.Id, $false, 'NskrySettings', $null) } 'Win32 Settings fallback')
            } finally {
                if ($hasPreview) { Move-Item -LiteralPath $temporarilyHidden -Destination $previewExe }
            }
        } elseif (!$Shortcut -or $NativeOpen) {
            $anchor = [IntPtr]((150 -shl 16) -bor 150)
            if (![SettingsResourceProbe]::PostMessage($main, 0x401, $anchor, [IntPtr]0x7b)) {
                throw 'Could not open the Core tray menu.'
            }
            [void](Wait-Window {
                $menu = [SettingsResourceProbe]::FindWindow($core.Id, $false, '#32768', $null)
                if ($menu -ne [IntPtr]::Zero -and [SettingsResourceProbe]::InvokeSettings($menu)) { $menu }
            } 'actionable tray Settings menu item')
        }
        if ($NativeOpen) {
            [void](Wait-Window { [SettingsResourceProbe]::FindWindow($core.Id, $false, 'NskrySettings', $null) } 'Win32 Settings before switching')
        }
        if ($AlreadyRunning) {
            $info.Arguments = $Shortcut.Arguments
            $launcher = [Diagnostics.Process]::Start($info)
            try {
                if (!$launcher.WaitForExit(5000) -or $launcher.ExitCode -ne 0) {
                    throw 'Preview shortcut did not hand off to the running Core.'
                }
            } finally { $launcher.Dispose() }
        }
        if ($Mode -eq 'WinUI') {
            [void](Wait-Window {
                foreach ($entry in [SettingsResourceProbe]::Descendants($core.Id, [SettingsResourceProbe]::Snapshot())) {
                    if ($entry.Name -ne 'Nscry.Settings.exe') { continue }
                    [SettingsResourceProbe]::FindWindow($entry.Pid, $false, $null, 'Nscry Settings (Preview)')
                }
            } 'WinUI Settings preview')
        } else {
            [void](Wait-Window { [SettingsResourceProbe]::FindWindow($core.Id, $false, 'NskrySettings', $null) } 'Win32 Settings')
        }
        $entry = if ($Shortcut) { 'Start menu shortcut' } elseif ($UsePreviewFallbackForNative) { 'preview fallback' } else { 'tray' }
        if ($NativeOpen -and [SettingsResourceProbe]::FindWindow($core.Id, $false, 'NskrySettings', $null) -ne [IntPtr]::Zero) {
            throw 'The native Settings window remained open during the preview.'
        }
        $phase = if ($NativeOpen) { ' after closing Win32 Settings' } elseif ($AlreadyRunning) { ' with Core already running' } else { '' }
        Write-Host "$Mode Settings opened from the $entry$phase."
    } finally {
        if (!$core.HasExited -and $main -ne [IntPtr]::Zero) {
            [void][SettingsResourceProbe]::PostMessage($main, 0x1f, [IntPtr]::Zero, [IntPtr]::Zero)
            [void][SettingsResourceProbe]::PostMessage($main, 0x10, [IntPtr]::Zero, [IntPtr]::Zero)
        }
        if (!$core.WaitForExit(5000)) { $core.Kill($true); $core.WaitForExit() }
        $core.Dispose()
    }
}

Start-Transcript -LiteralPath (Join-Path $output 'deployment.log')
try {
    Get-FileHash -LiteralPath $setup
    Invoke-Installer $setup 'install-default' -Selection @('/LANG=english')
    Check-PreviewInstallation $false
    Invoke-Settings 'Win32'
    $uninstaller = Join-Path $directory 'unins000.exe'
    Invoke-Installer $uninstaller 'uninstall-before-preview' -Remove
    Invoke-Installer $setup 'install-preview' -Selection @('/LANG=chinesesimplified', '/COMPONENTS=winui_preview')
    $shortcut = Check-PreviewInstallation $true
    Invoke-Settings 'Win32'
    Invoke-Settings 'WinUI' $shortcut
    Invoke-Settings 'WinUI' $shortcut -AlreadyRunning
    Invoke-Settings 'WinUI' $shortcut -AlreadyRunning -NativeOpen
    $hidden = $previewExe + '.disabled-for-test'
    Move-Item -LiteralPath $previewExe -Destination $hidden
    try {
        Invoke-Settings 'Fallback' $shortcut
        Invoke-Settings 'Fallback' $shortcut -AlreadyRunning
    }
    finally { Move-Item -LiteralPath $hidden -Destination $previewExe }
    $before = (Get-FileHash -LiteralPath $file).Hash
    Invoke-Installer $setup 'install-deselect' -Selection @('/LANG=english', '/TYPE=compact')
    Check-PreviewInstallation $false
    if ((Get-FileHash -LiteralPath $file).Hash -ne $before) { throw 'Deselecting preview changed user settings.' }
    if ($baseline) {
        Invoke-Installer $uninstaller 'uninstall-before-upgrade' -Remove
        Invoke-Installer $baseline 'install-baseline' -Selection @('/LANG=english', '/TYPE=compact')
        $before = (Get-FileHash -LiteralPath $file).Hash
        Invoke-Installer $setup 'install-upgrade' -Selection @('/LANG=english', '/TYPE=compact')
        if ((Get-FileHash -LiteralPath $file).Hash -ne $before) { throw 'Upgrade changed the settings file.' }
        if (Test-Path -LiteralPath (Join-Path $directory 'Nskry.exe')) { throw 'Upgrade left the old executable behind.' }
        Check-PreviewInstallation $false
        Invoke-Settings 'Win32'
        Write-Host 'Upgrade preserved settings bytes.'
    }
    Invoke-Installer $uninstaller 'uninstall' -Remove
    if ((Test-Path -LiteralPath (Join-Path $directory 'Nscry.exe')) -or
        (Test-Path -LiteralPath $previewDirectory) -or !(Test-Path -LiteralPath $file)) {
        throw 'Uninstall did not remove the app executables or preserve user settings.'
    }
    Write-Host 'PASS: default and preview installs, localized shortcut, deselection, configuration preservation, and uninstall.'
    if ($SkipDesktopChecks) { Write-Host 'SKIPPED: desktop launch and runtime fallback.' }
    else { Write-Host 'PASS: Win32 Settings, shortcut launches WinUI, and missing-companion fallback.' }
} finally {
    Stop-Transcript
}
