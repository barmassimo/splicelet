param([string]$DependencyPrefix)

. (Join-Path $PSScriptRoot 'runtime.ps1') -DependencyPrefix $DependencyPrefix
. (Join-Path $PSScriptRoot 'visual-studio.ps1')
$deploy = Join-Path $SpliceletPrefix 'bin\windeployqt6.exe'
$qtpaths = Join-Path $SpliceletPrefix 'bin\qtpaths6.exe'
foreach ($tool in $deploy, $qtpaths) {
    if (-not (Test-Path -LiteralPath $tool -PathType Leaf)) { throw "Missing Qt deployment tool '$tool'." }
}

$vc = Join-Path $SpliceletVs 'VC'
$msvcVersion = (Get-Content -LiteralPath (Join-Path $vc 'Auxiliary\Build\Microsoft.VCToolsVersion.default.txt') -Raw).Trim()
$redistVersion = (Get-Content -LiteralPath (Join-Path $vc 'Auxiliary\Build\Microsoft.VCRedistVersion.default.txt') -Raw).Trim()
$dumpbin = Join-Path $vc "Tools\MSVC\$msvcVersion\bin\Hostx64\x64\dumpbin.exe"
$redist = Join-Path $vc "Redist\MSVC\$redistVersion\x64"
$crt = @(Get-ChildItem -LiteralPath $redist -Directory -Filter 'Microsoft.VC*.CRT')
if ($crt.Count -ne 1 -or -not (Test-Path -LiteralPath $dumpbin -PathType Leaf)) {
    throw 'The Visual Studio x64 CRT redistributables or dumpbin are missing.'
}

& (Join-Path $PSScriptRoot 'build.ps1') -DependencyPrefix $SpliceletPrefix
$build = Join-Path $SpliceletCppRoot 'artifacts\build'
$output = Join-Path $SpliceletCppRoot 'artifacts\portable'
$null = New-Item -ItemType Directory -Path $output -Force
$package = 'Splicelet-Cpp-win-x64-' + (Get-Date -Format 'yyyyMMdd-HHmmss-fff')
$stage = Join-Path $output ('.stage-' + [guid]::NewGuid().ToString('N'))
$null = New-Item -ItemType Directory -Path $stage
$exe = Join-Path $stage 'splicelet-cpp.exe'
Copy-Item -LiteralPath (Join-Path $build 'Release\splicelet-cpp.exe') -Destination $exe
Copy-Item -LiteralPath $env:SPLICELET_FFMPEG -Destination $stage
Copy-Item -LiteralPath (Join-Path $SpliceletCppRoot 'LICENSE'), (Join-Path $build 'build_info.json') -Destination $stage

$plugins = Join-Path $stage 'plugins'
& $deploy --release --no-patchqt --no-compiler-runtime --no-ffmpeg --skip-plugin-types qmltooling `
    --include-plugins qsvg,qsvgicon,qoffscreen --qtpaths $qtpaths --qmldir (Join-Path $SpliceletCppRoot 'qml') `
    --plugindir $plugins --verbose 0 $exe
if ($LASTEXITCODE) { throw "Qt deployment failed ($LASTEXITCODE). See '$stage'." }

@'
[Paths]
Prefix = .
Plugins = plugins
QmlImports = qml
'@ | Set-Content -LiteralPath (Join-Path $stage 'qt.conf') -Encoding Ascii

# The Qt tool only handles Qt. Include and check the native runtime closure of
# the app, FFmpeg and the deployed Qt plugins and QML modules.
& $SpliceletCmake "-DPACKAGE_DIR:PATH=$stage" "-DSDK_BIN:PATH=$SpliceletPrefix\bin" `
    "-DCRT_DIR:PATH=$($crt[0].FullName)" "-DDUMPBIN:FILEPATH=$dumpbin" `
    -P (Join-Path $PSScriptRoot 'collect-portable-dlls.cmake')
if ($LASTEXITCODE) { throw "Native dependency collection failed ($LASTEXITCODE). See '$stage'." }

foreach ($required in 'plugins\platforms\qwindows.dll', 'qml\QtQuick\Controls\Basic\qmldir') {
    if (-not (Test-Path -LiteralPath (Join-Path $stage $required) -PathType Leaf)) {
        throw "Qt deployment did not include '$required'. See '$stage'."
    }
}
Rename-Item -LiteralPath $stage -NewName $package
Write-Host "Portable build: $(Join-Path $output $package)"
