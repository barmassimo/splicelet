param([string]$ReferenceRoot = (Join-Path $PSScriptRoot '..\..\splicelet'))
. (Join-Path $PSScriptRoot 'runtime.ps1')
$ReferenceRoot = (Resolve-Path -LiteralPath $ReferenceRoot).Path
$env:PYTHONDONTWRITEBYTECODE = '1'
$SpliceletExe = Join-Path $SpliceletCppRoot 'artifacts\build\Release\splicelet-cpp.exe'
& $SpliceletExe --self-test
if ($LASTEXITCODE) { throw 'Native self-test failed.' }
& (Join-Path $ReferenceRoot '.envs\video-tech\python.exe') (Join-Path $PSScriptRoot 'verify.py') --reference $ReferenceRoot
if ($LASTEXITCODE) { throw 'Python/native comparison failed. See artifacts/verification-*.' }
& (Join-Path $ReferenceRoot '.envs\video-tech\python.exe') (Join-Path $PSScriptRoot 'verify_editing.py') --reference $ReferenceRoot
if ($LASTEXITCODE) { throw 'Montage/export comparison failed. See artifacts/editing-tests-*.' }
& (Join-Path $ReferenceRoot '.envs\video-tech\python.exe') (Join-Path $PSScriptRoot 'verify_join.py')
if ($LASTEXITCODE) { throw 'Join verification failed. See artifacts/join-tests-*.' }
& (Join-Path $PSScriptRoot 'launch.ps1') -Source (Join-Path $SpliceletCppRoot 'artifacts\test-fixtures\v1\integration.mkv') -Muted -SmokeTest
