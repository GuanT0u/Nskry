# Build a disposable copy of Core with a direct entry into core.settings.
# The product checkout and the shipped binaries are left untouched.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Commit,
    [Parameter(Mandatory)][string]$OutputDirectory,
    [Parameter(Mandatory)][string]$SettingsDirectory
)

$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
$winui = (Resolve-Path -LiteralPath $SettingsDirectory).Path
$out = [IO.Path]::GetFullPath($OutputDirectory)
if (Test-Path -LiteralPath $out) { throw 'Use a new output directory.' }
$commitId = git -C $repo rev-parse "$Commit^{commit}"
if ($LASTEXITCODE -ne 0) { throw 'Source commit is unavailable.' }

[void](New-Item -ItemType Directory -Path $out)
$archive = Join-Path $out 'source.zip'
$source = Join-Path $out 'source'
$bin = Join-Path $out 'bin'
git -C $repo archive -o $archive $commitId -- CMakeLists.txt cmake sdk src plugins
if ($LASTEXITCODE -ne 0) { throw 'Could not archive the source commit.' }
Expand-Archive -LiteralPath $archive -DestinationPath $source
$file = Join-Path $source 'src/main.cpp'
$originalHash = (Get-FileHash -LiteralPath $file).Hash
$before = [IO.File]::ReadAllText($file)
$find = '    case WM_SETTINGS_REQUEST:'
if ([regex]::Matches($before, [regex]::Escape($find)).Count -ne 1) { throw 'Could not locate the settings dispatcher.' }
$insert = @'
    // Resource fixture only. This is the same command selected by the tray menu.
    case WM_APP + 0x6f0:
        if (wp == 0x4e534b) nskry::CommandRegistry::Instance().Execute(L"core.settings");
        return 0;
'@
[IO.File]::WriteAllText($file, $before.Replace($find, "$insert`n$find"), [Text.UTF8Encoding]::new($false))
cmake -S $source -B $bin -G Ninja '-DCMAKE_BUILD_TYPE=Release' '-DCMAKE_TRY_COMPILE_CONFIGURATION=Release' `
    '-DBUILD_TESTING=OFF' '-DNSKRY_OCR_MODEL_ENGINE=OFF'
if ($LASTEXITCODE -ne 0) { throw 'Fixture configuration failed.' }
cmake --build $bin --target Nscry --parallel 6
if ($LASTEXITCODE -ne 0) { throw 'Fixture build failed.' }
Copy-Item -LiteralPath $winui -Destination (Join-Path $bin 'settings-poc') -Recurse
[ordered]@{
    Commit = $commitId
    SourceFile = 'src/main.cpp'
    OriginalSha256 = $originalHash
    FixtureSha256 = (Get-FileHash -LiteralPath $file).Hash
    AddedMessageHandler = $insert
    ReleaseCore = Get-FileHash -LiteralPath (Join-Path $bin 'Nscry.exe')
    DefaultHeapSettings = Get-FileHash -LiteralPath (Join-Path $bin 'settings-poc/Nscry.Settings.exe')
} | ConvertTo-Json -Depth 3 | Set-Content -LiteralPath (Join-Path $out 'fixture.json') -Encoding utf8
