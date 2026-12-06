param([string]$ReferenceRoot, [string]$DependencyPrefix)
. (Join-Path $PSScriptRoot 'runtime.ps1') -DependencyPrefix $DependencyPrefix -ReferenceRoot $ReferenceRoot
. (Join-Path $PSScriptRoot 'visual-studio.ps1')
$SpliceletBuild = Join-Path $SpliceletCppRoot 'artifacts\build'
$cache = Join-Path $SpliceletBuild 'CMakeCache.txt'
$configureOptions = @()
if (Test-Path -LiteralPath $cache) {
    $prefixEntry = Select-String -LiteralPath $cache -Pattern '^CMAKE_PREFIX_PATH:[^=]+=(.*)$'
    if (-not $prefixEntry -or $prefixEntry.Matches[0].Groups[1].Value -ne $SpliceletPrefix) {
        $configureOptions += '--fresh'
    }
}
& $SpliceletCmake @configureOptions -S $SpliceletCppRoot -B $SpliceletBuild -G 'Visual Studio 18 2026' -A x64 "-DCMAKE_PREFIX_PATH=$SpliceletPrefix"
if ($LASTEXITCODE) { throw "CMake configuration failed ($LASTEXITCODE)." }
& $SpliceletCmake --build $SpliceletBuild --config Release --target splicelet-cpp --parallel 4
if ($LASTEXITCODE) { throw "Compilation failed ($LASTEXITCODE)." }
