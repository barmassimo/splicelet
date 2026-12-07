param(
    [string]$ReferenceRoot,
    [string]$Source,
    [switch]$Muted,
    [switch]$SmokeTest,
    [string]$Output,
    [string]$DependencyPrefix
)
. (Join-Path $PSScriptRoot 'runtime.ps1') -DependencyPrefix $DependencyPrefix -ReferenceRoot $ReferenceRoot
$SpliceletExe = Join-Path $SpliceletRoot 'artifacts\build\Release\splicelet.exe'
if (-not (Test-Path -LiteralPath $SpliceletExe)) { throw 'Build first: powershell -NoProfile -File scripts/build.ps1' }
$SpliceletArgs = @()
if ($Source) { $SpliceletArgs += (Resolve-Path -LiteralPath $Source).Path }
if ($Muted) { $SpliceletArgs += '--muted' }
if ($SmokeTest) {
    $SpliceletArgs += '--smoke-test'
    if (-not $Output) { $Output = Join-Path $SpliceletRoot ('artifacts\smoke-' + (Get-Date -Format 'yyyyMMdd-HHmmss-fff')) }
}
if ($Output) { $SpliceletArgs += @('--output', $Output) }
& $SpliceletExe @SpliceletArgs | Write-Output
exit $LASTEXITCODE
