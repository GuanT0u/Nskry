# Nscry Setup

`NskrySetup.iss` creates a per-user installer with Inno Setup 6.5 or later and its bundled
Simplified Chinese messages. The wizard offers English and Simplified Chinese.
If the compiler installation does not include the language file, pass its absolute path as
`/DChineseMessagesFile=...`.
[Inno Setup language files](https://jrsoftware.org/inno-setup/translations). It installs
the executable under `%LOCALAPPDATA%\\Programs\\Nscry` for a fresh installation.
Upgrades reuse the existing installation directory. Runtime data stays in
`%LOCALAPPDATA%\\Nskry` so existing settings and installed plugins carry forward.

## Release build

1. From the repository root, configure and build with CMake/Ninja in Release
   mode. This builds `..\\build\\Nscry.exe` and generates the official bundled
   packages under `installer\\bundled` (currently `nskry-scroll.nskryplugin`,
   `nskry-ocr.nskryplugin`, `nskry-ocr-provider.nskryplugin` and `nskry-record.nskryplugin`).
2. Optionally place additional official signed/hashed `.nskryplugin` files in
   `installer\\bundled` using the names in the script.
3. Build the Release x64 WinUI Settings companion, then compile the single
   installer as shown below.

Setup checks the central x64 Visual C++ runtime before writing Nscry files
or installing plugins. For an offline installer, pass
`/DVcRedistPath=<absolute path to the signed Microsoft x64 Redistributable>`.
Verify its Microsoft Authenticode signature before packaging. Setup asks
for elevation only if the runtime needs installation and uses the bundled
payload offline. Without that build option, Setup tells the user how to
install the prerequisite when it is missing. A runtime restart request must
be completed before Setup continues. Uninstall leaves the shared runtime installed.

The optional packages are not copied directly into the plugin directory.
Setup invokes `Nscry.exe --install-plugin ... --silent --source official --with-ocr-provider`, so
Setup, Settings, drag/drop, and updates share exactly one package-validation
and staging pipeline. Setup offers a retry if an optional plugin fails. Silent setup logs the failure and continues with the core installation.

The installer now ships LICENSE, the full GPLv3 COPYING, PLUGIN_EXCEPTION and the third-party
plugin policy. This does not by itself satisfy all corresponding-source or
model-weight attribution obligations: follow the release checklist in
`docs/governance/distribution_and_brand_protection.md`.
`--source official` is installation provenance, not cryptographic certification.
Do not advertise signature verification until the official catalog trust-root
and release-signing work is implemented. Crop/annotation are Core, not an
optional prerequisite plugin. When building in `build/verify`, do not compile
Setup against an old `build/Nscry.exe`; align its source with the tested binary.

Build `src/settings-poc/Nskry.Settings.vcxproj` as Release x64 with
`SettingsHeap=Default`. Provide the tested Core executable and the complete
self-contained Settings output when compiling:

```powershell
$coreExe = (Resolve-Path build/verify/Nscry.exe).Path
$settingsDir = (Resolve-Path build/ui-architecture/winui-poc/Default/settings-poc).Path
$redist = (Resolve-Path build/translate-release/0.4.0-rc4/VC_redist.x64.exe).Path
ISCC.exe "/DCoreExePath=$coreExe" "/DWinUISettingsDir=$settingsDir" "/DVcRedistPath=$redist" installer/NskrySetup.iss
```

On a fresh installation, **Install WinUI 3 Settings Preview** is unchecked.
Selecting it installs the companion and adds **Nscry Settings (Preview)** to
the Start menu. For silent setup, `/COMPONENTS=core,winui_preview` opts in.
Deselecting the component during setup removes its files and shortcut.
Standard Core startup opens Win32 Settings from the tray. The preview shortcut
can also open WinUI from the running Core.
