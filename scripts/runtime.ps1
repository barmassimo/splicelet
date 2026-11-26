param([string]$ReferenceRoot = (Join-Path $PSScriptRoot '..\..\splicelet'))
$ErrorActionPreference = 'Stop'
$ReferenceRoot = (Resolve-Path -LiteralPath $ReferenceRoot).Path
$SpliceletPrefix = Join-Path $ReferenceRoot '.envs\video-tech\Library'
if (-not (Test-Path -LiteralPath (Join-Path $SpliceletPrefix 'lib\avformat.lib'))) {
    throw 'The reference checkout needs its existing video-tech environment. No installation was attempted.'
}
$env:PATH = "$SpliceletPrefix\lib\qt6\bin;$SpliceletPrefix\bin;$env:PATH"
$env:QT_PLUGIN_PATH = Join-Path $SpliceletPrefix 'lib\qt6\plugins'
$env:QML_IMPORT_PATH = Join-Path $SpliceletPrefix 'lib\qt6\qml'
$env:QT_QPA_PLATFORM_PLUGIN_PATH = Join-Path $SpliceletPrefix 'lib\qt6\plugins\platforms'
$SpliceletCppRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$env:SPLICELET_FFMPEG = Join-Path $SpliceletPrefix 'bin\ffmpeg.exe'
