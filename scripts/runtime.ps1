param([string]$DependencyPrefix, [string]$ReferenceRoot)
$ErrorActionPreference = 'Stop'
$SpliceletRoot = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
if ($ReferenceRoot) {
    if ($DependencyPrefix) { throw 'Specify either -DependencyPrefix or -ReferenceRoot.' }
    $ReferenceRoot = (Resolve-Path -LiteralPath $ReferenceRoot).Path
    $DependencyPrefix = Join-Path $ReferenceRoot '.envs\video-tech\Library'
}
if (-not $DependencyPrefix) {
    $sdk = Join-Path $SpliceletRoot 'artifacts\conda\splicelet-cpp'
    $lock = Join-Path $PSScriptRoot 'sdk-win-64.lock'
    $state = Join-Path $sdk 'conda-meta\splicelet-sdk-lock.sha256'
    # Windows PowerShell may start without the Get-FileHash command available.
    $sha256 = [System.Security.Cryptography.SHA256]::Create()
    try {
        $lockHash = [BitConverter]::ToString($sha256.ComputeHash([IO.File]::ReadAllBytes($lock))).Replace('-', '')
    } finally {
        $sha256.Dispose()
    }
    if (-not (Test-Path -LiteralPath $state -PathType Leaf) -or
        (Get-Content -LiteralPath $state -Raw).Trim() -ne $lockHash) {
        throw 'Set up the local SDK first: powershell -NoProfile -File scripts/prepare-sdk.ps1'
    }
    $DependencyPrefix = Join-Path $sdk 'Library'
}
foreach ($required in 'lib\avformat.lib', 'bin\Qt6Core.dll', 'bin\ffmpeg.exe') {
    if (-not (Test-Path -LiteralPath (Join-Path $DependencyPrefix $required) -PathType Leaf)) {
        throw "The Qt/FFmpeg SDK is incomplete at '$DependencyPrefix'. See docs/DEVELOPMENT.md."
    }
}
$SpliceletPrefix = (Resolve-Path -LiteralPath $DependencyPrefix).Path
$env:PATH = "$SpliceletPrefix\lib\qt6\bin;$SpliceletPrefix\bin;$env:PATH"
$env:QT_PLUGIN_PATH = Join-Path $SpliceletPrefix 'lib\qt6\plugins'
$env:QML_IMPORT_PATH = Join-Path $SpliceletPrefix 'lib\qt6\qml'
$env:QT_QPA_PLATFORM_PLUGIN_PATH = Join-Path $SpliceletPrefix 'lib\qt6\plugins\platforms'
$env:SPLICELET_FFMPEG = Join-Path $SpliceletPrefix 'bin\ffmpeg.exe'
