$SpliceletVswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path -LiteralPath $SpliceletVswhere)) { throw 'Visual Studio Installer / vswhere is missing.' }
$SpliceletVs = & $SpliceletVswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $SpliceletVs) { throw 'Visual Studio C++ x64 tools are missing. No installation was attempted.' }
$SpliceletCmake = Join-Path $SpliceletVs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
if (-not (Test-Path -LiteralPath $SpliceletCmake)) { throw 'Visual Studio CMake tools are missing.' }
