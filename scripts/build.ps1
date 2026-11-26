param([string]$ReferenceRoot = (Join-Path $PSScriptRoot '..\..\splicelet'))
. (Join-Path $PSScriptRoot 'runtime.ps1') -ReferenceRoot $ReferenceRoot
$SpliceletVswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path -LiteralPath $SpliceletVswhere)) { throw 'Visual Studio Installer / vswhere is missing.' }
$SpliceletVs = & $SpliceletVswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $SpliceletVs) { throw 'Visual Studio C++ x64 tools are missing. No installation was attempted.' }
$SpliceletCmake = Join-Path $SpliceletVs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
if (-not (Test-Path -LiteralPath $SpliceletCmake)) { throw 'Visual Studio CMake tools are missing.' }
$SpliceletBuild = Join-Path $SpliceletCppRoot 'artifacts\build'
& (Join-Path $ReferenceRoot '.envs\video-tech\python.exe') (Join-Path $PSScriptRoot 'build-icon.py')
if ($LASTEXITCODE) { throw 'Application icon generation failed.' }
& $SpliceletCmake -S $SpliceletCppRoot -B $SpliceletBuild -G 'Visual Studio 18 2026' -A x64 "-DCMAKE_PREFIX_PATH=$SpliceletPrefix" "-DREFERENCE_ROOT=$ReferenceRoot"
if ($LASTEXITCODE) { throw "CMake configuration failed ($LASTEXITCODE)." }
& $SpliceletCmake --build $SpliceletBuild --config Release --parallel 4
if ($LASTEXITCODE) { throw "Compilation failed ($LASTEXITCODE)." }
