param(
    [Parameter(Mandatory=$true)][string]$RuntimePython,
    [Parameter(Mandatory=$true)][string]$OutputRoot,
    [string]$RuyCpuLibrary,
    [switch]$UseSystemCrt
)
$ErrorActionPreference = 'Stop'
if ($UseSystemCrt -and !$RuyCpuLibrary) { throw 'UseSystemCrt requires the Windows Ruy CPU variant.' }
$workerSource = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../src/offline_worker.py'))
$outputPath = [IO.Path]::GetFullPath($OutputRoot)
New-Item -ItemType Directory -Force -Path $outputPath | Out-Null
$variant = @()
if ($RuyCpuLibrary) {
    $cpuLibrary = (Resolve-Path -LiteralPath $RuyCpuLibrary).Path
    if ([IO.Path]::GetFileName($cpuLibrary) -ne 'ctranslate2.dll') { throw 'Expected a CTranslate2 CPU DLL.' }
    $marker = Join-Path $outputPath 'nskry-ruy-cpu'
    New-Item -ItemType File -Path $marker -Force | Out-Null
    # The offline worker uses DPAPI and local files. Python's optional OpenSSL
    # modules are unrelated to this path and the host handles online HTTPS.
    $variant = @('--add-data', "$marker;.", '--exclude-module', 'ssl',
        '--exclude-module', '_ssl', '--exclude-module', '_hashlib')
}
# An explicitly prepared runtime-only environment is required. No pip/network here.
& $RuntimePython -m PyInstaller --noconfirm --onedir --name nskry-translate-worker `
    --noupx --collect-all ctranslate2 --exclude-module torch --exclude-module transformers `
    --exclude-module tensorflow @variant --distpath (Join-Path $outputPath 'dist') `
    --workpath (Join-Path $outputPath 'work') --specpath $outputPath $workerSource
if ($LASTEXITCODE -ne 0) { throw 'Offline worker freeze failed.' }
if ($RuyCpuLibrary) {
    $internal = Join-Path $outputPath 'dist/nskry-translate-worker/_internal'
    # Verify the replacement against the collected Python extension before
    # removing native libraries from the pinned Windows wheel.
    $runtimeOptions = @()
    if ($UseSystemCrt) { $runtimeOptions += '--use-system-crt' }
    & $RuntimePython (Join-Path $PSScriptRoot 'stage_ruy_runtime.py') $internal $cpuLibrary @runtimeOptions
    if ($LASTEXITCODE -ne 0) { throw 'Ruy runtime staging failed.' }
}
