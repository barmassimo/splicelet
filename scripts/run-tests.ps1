param([string]$BaselineTag, [switch]$PythonReference, [string]$ReferenceRoot)

$compareWithPython = $PythonReference -or $PSBoundParameters.ContainsKey('ReferenceRoot')
if ($compareWithPython -and $BaselineTag) { throw 'Choose either a C++ baseline tag or a Python comparison.' }
if ($compareWithPython) {
    if (-not $ReferenceRoot) { $ReferenceRoot = Join-Path $PSScriptRoot '..\..\splicelet' }
    $reference = (Resolve-Path -LiteralPath $ReferenceRoot).Path
}
. (Join-Path $PSScriptRoot 'runtime.ps1')
$env:PYTHONDONTWRITEBYTECODE = '1'
$SpliceletExe = Join-Path $SpliceletCppRoot 'artifacts\build\Release\splicelet-cpp.exe'
& $SpliceletExe --self-test
if ($LASTEXITCODE) { throw 'Native self-test failed.' }
if ($compareWithPython) {
    $testPython = Join-Path $reference '.envs\video-tech\python.exe'
    & $testPython (Join-Path $PSScriptRoot 'verify.py') --reference $reference
    if ($LASTEXITCODE) { throw 'Python/native comparison failed. See artifacts/verification-*.' }
    & $testPython (Join-Path $PSScriptRoot 'verify_editing.py') --reference $reference
    if ($LASTEXITCODE) { throw 'Montage/export comparison failed. See artifacts/editing-tests-*.' }
    $output = Join-Path $SpliceletCppRoot ('artifacts\python-suite-' + (Get-Date -Format 'yyyyMMdd-HHmmss-fff'))
} else {
    . (Join-Path $PSScriptRoot 'test-baseline.ps1')
    $baseline = Get-TestBaseline $SpliceletCppRoot $BaselineTag
    $portable = Get-VerifiedBaselinePortable $baseline
    $testPython = Join-Path (Split-Path -Parent $SpliceletPrefix) 'python.exe'
    $output = Join-Path $SpliceletCppRoot ('artifacts\baseline-tests-' + (Get-Date -Format 'yyyyMMdd-HHmmss-fff'))
    Write-Host "Comparing with $($baseline.Tag) at $($baseline.Commit)."
    & $testPython (Join-Path $PSScriptRoot 'verify_baseline.py') --baseline $portable --output $output
    if ($LASTEXITCODE) { throw "C++ baseline comparison failed. See '$output'." }
}
& $testPython (Join-Path $PSScriptRoot 'verify_join.py')
if ($LASTEXITCODE) { throw 'Join verification failed. See artifacts/join-tests-*.' }
& (Join-Path $PSScriptRoot 'launch.ps1') -Source (Join-Path $SpliceletCppRoot 'artifacts\test-fixtures\v1\integration.mkv') -Output (Join-Path $output 'launcher') -Muted -SmokeTest
