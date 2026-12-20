; Build with Inno Setup 6.5+ after creating the Release build in ..\\build.
; Optional official packages belong in installer\\bundled and are always sent
; through Nscry.exe's PackageManager CLI, never installed by Setup itself.

#define AppName "Nscry"
#define AppVersion "0.5.3"
#define AppPublisher "Nscry"
#define AppExeName "Nscry.exe"
#define SettingsPreviewEn "Nscry Settings (Preview)"
#define SettingsPreviewZh "Nscry 设置（预览）"
#ifndef CoreExePath
#define CoreExePath "..\build\Nscry.exe"
#endif
#ifndef WinUISettingsDir
#define WinUISettingsDir "..\build\settings-poc"
#endif
#ifndef ChineseMessagesFile
#define ChineseMessagesFile "compiler:Languages\ChineseSimplified.isl"
#endif

[Setup]
AppId={{40ECBBFC-9FA7-4244-A481-0BDEA535E373}
AppName={#AppName}
AppVersion={#AppVersion}
AppPublisher={#AppPublisher}
DefaultDirName={localappdata}\Programs\Nscry
DefaultGroupName=Nscry
UsePreviousGroup=no
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
OutputDir=..\dist
OutputBaseFilename=NscrySetup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
SetupIconFile=..\src\ui\resources\nskry.ico
UninstallDisplayIcon={app}\{#AppExeName}
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"
Name: "chinesesimplified"; MessagesFile: "{#ChineseMessagesFile}"

[CustomMessages]
english.FullInstall=Full installation
chinesesimplified.FullInstall=完整安装
english.CoreOnly=Core only
chinesesimplified.CoreOnly=仅安装核心
english.CustomInstall=Custom installation
chinesesimplified.CustomInstall=自定义安装
english.CoreName=Nscry Core
chinesesimplified.CoreName=Nscry 核心
english.QrName=Official plugin: QR Code
chinesesimplified.QrName=官方插件：二维码
english.ScrollName=Official plugin: Long Screenshot
chinesesimplified.ScrollName=官方插件：长截图
english.OcrName=Official plugin: Text recognition
chinesesimplified.OcrName=官方插件：文字识别
english.RecordName=Official plugin: Screen recording
chinesesimplified.RecordName=官方插件：录屏
english.StartOnSignIn=Start Nscry when I sign in
chinesesimplified.StartOnSignIn=登录 Windows 时启动 Nscry
english.LaunchAfterInstall=Launch Nscry after installation
chinesesimplified.LaunchAfterInstall=安装后启动 Nscry
english.InstallOptions=Options:
chinesesimplified.InstallOptions=安装选项
english.LaunchApp=Launch Nscry
chinesesimplified.LaunchApp=启动 Nscry
english.InstallSettingsPreview=Install WinUI 3 Settings Preview
chinesesimplified.InstallSettingsPreview=安装 WinUI 3 设置预览
english.SettingsPreview={#SettingsPreviewEn}
chinesesimplified.SettingsPreview={#SettingsPreviewZh}
english.PluginInstallError=%1 could not be installed. Retry the plugin installation, or skip it and finish installing Nscry.
chinesesimplified.PluginInstallError=无法安装 %1。可重试安装该插件，或跳过并完成 Nscry 安装。
english.VcRuntimeRequired=Install the Microsoft Visual C++ x64 Redistributable, then run Nscry Setup again. Download it from https://aka.ms/vc14/vc_redist.x64.exe
chinesesimplified.VcRuntimeRequired=请安装 Microsoft Visual C++ x64 运行库，再重新运行 Nscry 安装程序。下载地址 https://aka.ms/vc14/vc_redist.x64.exe
english.VcRuntimeFailed=The Microsoft Visual C++ x64 runtime could not be installed (code %1). Install it and retry Nscry Setup.
chinesesimplified.VcRuntimeFailed=无法安装 Microsoft Visual C++ x64 运行库（代码 %1）。请安装运行库后重试。
english.VcRuntimeRestart=Restart Windows to finish installing the Visual C++ runtime, then run Nscry Setup again.
chinesesimplified.VcRuntimeRestart=请重启 Windows 完成 Visual C++ 运行库安装，然后重新运行 Nscry 安装程序。

[Types]
Name: "full"; Description: "{cm:FullInstall}"
Name: "compact"; Description: "{cm:CoreOnly}"
Name: "custom"; Description: "{cm:CustomInstall}"; Flags: iscustom

[Components]
Name: "core"; Description: "{cm:CoreName}"; Types: full compact custom; Flags: fixed
Name: "winui_preview"; Description: "{cm:InstallSettingsPreview}"; Flags: disablenouninstallwarning
#ifexist "bundled\nskry-scroll.nskryplugin"
Name: "plugin_scroll"; Description: "{cm:ScrollName}"; Types: full
#endif
#ifexist "bundled\nskry-qr.nskryplugin"
Name: "plugin_qr"; Description: "{cm:QrName}"; Types: full
#endif
#ifexist "bundled\nskry-ocr.nskryplugin"
Name: "plugin_ocr"; Description: "{cm:OcrName}"; Types: full
#endif
#ifexist "bundled\nskry-record.nskryplugin"
Name: "plugin_record"; Description: "{cm:RecordName}"; Types: full
#endif

[Tasks]
Name: "startup"; Description: "{cm:StartOnSignIn}"; GroupDescription: "{cm:InstallOptions}"; Flags: checkedonce
Name: "launch"; Description: "{cm:LaunchAfterInstall}"; GroupDescription: "{cm:InstallOptions}"; Flags: checkedonce

[Files]
#ifdef VcRedistPath
Source: "{#VcRedistPath}"; DestName: "nskry-vc-redist-x64.exe"; Flags: dontcopy
#endif
Source: "{#CoreExePath}"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#WinUISettingsDir}\Nscry.Settings.exe"; DestDir: "{app}\settings-poc"; Components: winui_preview; Flags: ignoreversion
Source: "{#WinUISettingsDir}\*"; DestDir: "{app}\settings-poc"; Components: winui_preview; Excludes: "Nscry.Settings.exe,*.pdb,*.ilk"; Flags: ignoreversion recursesubdirs
Source: "..\LICENSE"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\COPYING"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\PLUGIN_EXCEPTION"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\docs\plugins\third_party_policy.md"; DestDir: "{app}\docs"; Flags: ignoreversion
; A component is shown only when its package exists at installer compile time.
#ifexist "bundled\nskry-scroll.nskryplugin"
Source: "bundled\nskry-scroll.nskryplugin"; DestDir: "{app}\bundled"; Components: plugin_scroll; Flags: ignoreversion skipifsourcedoesntexist
#endif
#ifexist "bundled\nskry-qr.nskryplugin"
Source: "bundled\nskry-qr.nskryplugin"; DestDir: "{app}\bundled"; Components: plugin_qr; Flags: ignoreversion skipifsourcedoesntexist
#endif
#ifexist "bundled\nskry-ocr.nskryplugin"
Source: "bundled\nskry-ocr-provider.nskryplugin"; DestDir: "{app}\bundled"; Components: plugin_ocr; Flags: ignoreversion
Source: "bundled\nskry-ocr.nskryplugin"; DestDir: "{app}\bundled"; Components: plugin_ocr; Flags: ignoreversion skipifsourcedoesntexist
#endif
#ifexist "bundled\nskry-record.nskryplugin"
Source: "bundled\nskry-record.nskryplugin"; DestDir: "{app}\bundled"; Components: plugin_record; Flags: ignoreversion skipifsourcedoesntexist
#endif

[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "Nskry"; ValueData: """{app}\{#AppExeName}"""; Tasks: startup; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "Nskry"; ValueData: """{app}\{#AppExeName}"""; Check: HasLegacyStartupCommand; Flags: uninsdeletevalue

[Icons]
Name: "{group}\{cm:SettingsPreview}"; Filename: "{app}\{#AppExeName}"; Parameters: "--settings-poc --open-settings"; Components: winui_preview

[InstallDelete]
; Retire the preview payload from earlier installers and discard stale preview links when switching languages.
Type: files; Name: "{app}\Nskry.exe"
Type: files; Name: "{app}\settings-poc\Nskry.Settings.exe"
Type: files; Name: "{autoprograms}\Nskry\Nskry Settings (Preview).lnk"
Type: files; Name: "{autoprograms}\Nskry\Nskry 设置（预览）.lnk"
Type: filesandordirs; Name: "{app}\settings-poc"; Components: not winui_preview
Type: files; Name: "{group}\{#SettingsPreviewEn}.lnk"
Type: files; Name: "{group}\{#SettingsPreviewZh}.lnk"

[Run]
Filename: "{app}\{#AppExeName}"; Description: "{cm:LaunchApp}"; Tasks: launch; Flags: nowait postinstall skipifsilent

[Code]
function HasLegacyStartupCommand: Boolean;
var
  Command: String;
begin
  Result := RegQueryStringValue(HKCU, 'Software\Microsoft\Windows\CurrentVersion\Run', 'Nskry', Command) and
    (CompareText(Command, '"' + ExpandConstant('{app}\Nskry.exe') + '"') = 0);
end;

function HasRuntimeFile(const Name: String): Boolean;
var
  FileVersion: Int64;
begin
  Result := GetPackedVersion(ExpandConstant('{sys}\' + Name), FileVersion) and
    (ComparePackedVersion(FileVersion, PackVersionComponents(14, 50, 35717, 0)) >= 0);
end;

function HasVcRuntime: Boolean;
begin
  Result := HasRuntimeFile('msvcp140.dll') and HasRuntimeFile('msvcp140_atomic_wait.dll') and
    HasRuntimeFile('msvcp140_1.dll') and HasRuntimeFile('vcruntime140.dll') and
    HasRuntimeFile('vcruntime140_1.dll') and HasRuntimeFile('concrt140.dll');
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
#ifdef VcRedistPath
var
  Redist: String;
  ResultCode: Integer;
#endif
begin
  Result := '';
  if HasVcRuntime then begin
    Log('Compatible Visual C++ x64 runtime already installed.');
    Exit;
  end;
#ifdef VcRedistPath
  ExtractTemporaryFile('nskry-vc-redist-x64.exe');
  Redist := ExpandConstant('{tmp}\nskry-vc-redist-x64.exe');
  if not ShellExec('runas', Redist, '/install /quiet /norestart', '', SW_HIDE, ewWaitUntilTerminated, ResultCode) then begin
    Result := FmtMessage(CustomMessage('VcRuntimeFailed'), [IntToStr(ResultCode)]);
    Exit;
  end;
  Log('Visual C++ Redistributable returned ' + IntToStr(ResultCode) + '.');
  if (ResultCode = 3010) or (ResultCode = 1641) then begin
    NeedsRestart := True;
    Result := CustomMessage('VcRuntimeRestart');
  end else if ((ResultCode <> 0) and (ResultCode <> 1638)) or not HasVcRuntime then
    Result := FmtMessage(CustomMessage('VcRuntimeFailed'), [IntToStr(ResultCode)]);
#else
  Result := CustomMessage('VcRuntimeRequired');
#endif
end;

procedure InstallBundledPlugin(const Component, FileName, DisplayName: String);
var
  PackagePath: String;
  ResultCode: Integer;
  Installed: Boolean;
  Response: Integer;
begin
  if not WizardIsComponentSelected(Component) then
    Exit;
  PackagePath := ExpandConstant('{app}\bundled\' + FileName);
  repeat
    ResultCode := 0;
    Installed := FileExists(PackagePath) and
      Exec(ExpandConstant('{app}\{#AppExeName}'), '--install-plugin "' + PackagePath +
        '" --silent --source official --with-ocr-provider', '', SW_HIDE, ewWaitUntilTerminated, ResultCode) and
      (ResultCode = 0);
    if Installed then
      Exit;
    Log('Unable to install bundled plugin ' + FileName + ' (code ' + IntToStr(ResultCode) + ').');
    if WizardSilent then
      Exit;
    Response := MsgBox(FmtMessage(CustomMessage('PluginInstallError'), [DisplayName]),
      mbError, MB_RETRYCANCEL);
  until Response <> IDRETRY;
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep <> ssPostInstall then
    Exit;
#ifexist "bundled\nskry-scroll.nskryplugin"
  InstallBundledPlugin('plugin_scroll', 'nskry-scroll.nskryplugin', CustomMessage('ScrollName'));
#endif
#ifexist "bundled\nskry-qr.nskryplugin"
  InstallBundledPlugin('plugin_qr', 'nskry-qr.nskryplugin', CustomMessage('QrName'));
#endif
#ifexist "bundled\nskry-ocr.nskryplugin"
  InstallBundledPlugin('plugin_ocr', 'nskry-ocr.nskryplugin', CustomMessage('OcrName'));
#endif
#ifexist "bundled\nskry-record.nskryplugin"
  InstallBundledPlugin('plugin_record', 'nskry-record.nskryplugin', CustomMessage('RecordName'));
#endif
end;
