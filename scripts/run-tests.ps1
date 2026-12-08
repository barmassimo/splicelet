param([string]$BaselineTag)

. (Join-Path $PSScriptRoot 'runtime.ps1')
$env:PYTHONDONTWRITEBYTECODE = '1'
$SpliceletExe = Join-Path $SpliceletRoot 'artifacts\build\Release\splicelet.exe'
& $SpliceletExe --self-test | Write-Output
if ($LASTEXITCODE) { throw 'Native self-test failed.' }
. (Join-Path $PSScriptRoot 'test-baseline.ps1')
$baseline = Get-TestBaseline $SpliceletRoot $BaselineTag
$portable = Get-VerifiedBaselinePortable $baseline
$testPython = Join-Path (Split-Path -Parent $SpliceletPrefix) 'python.exe'
$output = Join-Path $SpliceletRoot ('artifacts\baseline-tests-' + (Get-Date -Format 'yyyyMMdd-HHmmss-fff'))
Write-Host "Comparing with $($baseline.Tag) at $($baseline.Commit)."
& $testPython (Join-Path $PSScriptRoot 'verify_baseline.py') --baseline $portable --output $output
if ($LASTEXITCODE) { throw "C++ baseline comparison failed. See '$output'." }
& $testPython (Join-Path $PSScriptRoot 'verify_join.py')
if ($LASTEXITCODE) { throw 'Join verification failed. See artifacts/join-tests-*.' }
& (Join-Path $PSScriptRoot 'launch.ps1') -Source (Join-Path $SpliceletRoot 'artifacts\test-fixtures\v1\integration.mkv') -Output (Join-Path $output 'launcher') -Muted -SmokeTest
