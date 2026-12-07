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
$build = Join-Path $SpliceletRoot 'artifacts\build'
$output = Join-Path $SpliceletRoot 'artifacts\portable'
$null = New-Item -ItemType Directory -Path $output -Force
$output = (Resolve-Path -LiteralPath $output).ProviderPath
$package = Join-Path $output 'Splicelet-win-x64'
$buildId = [guid]::NewGuid().ToString('N')
$stage = Join-Path $output ('.stage-' + $buildId)
$null = New-Item -ItemType Directory -Path $stage
$exe = Join-Path $stage 'splicelet.exe'
Copy-Item -LiteralPath (Join-Path $build 'Release\splicelet.exe') -Destination $exe
Copy-Item -LiteralPath $env:SPLICELET_FFMPEG -Destination $stage
Copy-Item -LiteralPath (Join-Path $SpliceletRoot 'LICENSE'), (Join-Path $build 'build_info.json') -Destination $stage

$plugins = Join-Path $stage 'plugins'
& $deploy --release --no-patchqt --no-compiler-runtime --no-ffmpeg --skip-plugin-types qmltooling `
    --include-plugins qsvg,qsvgicon,qoffscreen --qtpaths $qtpaths --qmldir (Join-Path $SpliceletRoot 'qml') `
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
# Keep the previous package available until the replacement has been assembled.
$previous = Join-Path $output ('.previous-' + $buildId)
$savedPrevious = $false
if (Test-Path -LiteralPath $package) {
    $item = Get-Item -LiteralPath $package -Force
    if (-not $item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw "The portable destination '$package' must be a regular directory. See '$stage'."
    }
    try {
        [IO.Directory]::Move($package, $previous)
        $savedPrevious = $true
    } catch {
        throw "Could not move the previous portable at '$package'. Close Splicelet and retry. $($_.Exception.Message)"
    }
}
try {
    [IO.Directory]::Move($stage, $package)
} catch {
    if ($savedPrevious -and -not (Test-Path -LiteralPath $package)) {
        try {
            [IO.Directory]::Move($previous, $package)
        } catch {
            throw "Could not publish the new portable or restore the previous one. The previous package is at '$previous' and the new one is at '$stage'. $($_.Exception.Message)"
        }
    }
    throw
}
if ($savedPrevious) {
    try {
        $previousItem = Get-Item -LiteralPath $previous -Force
        if ($previousItem.Parent.FullName -ne $output -or
            ($previousItem.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw 'The backup is outside the expected package directory or is a reparse point.'
        }
        [IO.Directory]::Delete($previousItem.FullName, $true)
    } catch {
        Write-Warning "The new portable is ready, but the previous package could not be removed from '$previous'. $($_.Exception.Message)"
    }
}
Write-Host "Portable build: $package"
