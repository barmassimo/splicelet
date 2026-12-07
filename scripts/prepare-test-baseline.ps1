param([string]$BaselineTag, [string]$PortablePath)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
. (Join-Path $PSScriptRoot 'test-baseline.ps1')
$baseline = Get-TestBaseline $root $BaselineTag
if (Test-Path -LiteralPath $baseline.Directory) {
    $existing = Get-VerifiedBaselinePortable $baseline
    Write-Host "Baseline already prepared: $existing"
    return
}

$restored = -not $PortablePath
if ($restored) {
    $build = Join-Path $root ('artifacts\baseline-build-' + [guid]::NewGuid().ToString('N').Substring(0,8))
    $source = Join-Path $build 'source'
    $archive = Join-Path $build 'source.zip'
    $null = New-Item -ItemType Directory -Path $build
    git -C $root archive --format=zip "--output=$archive" $baseline.Commit
    if ($LASTEXITCODE) { throw "Could not archive $($baseline.Tag)." }
    Expand-Archive -LiteralPath $archive -DestinationPath $source
    $tagLock = Join-Path $source 'scripts\sdk-win-64.lock'
    $currentLock = Join-Path $root 'scripts\sdk-win-64.lock'
    $dependencyPrefix = $null
    $tagDependencies = (Get-Content -LiteralPath $tagLock) -join "`n"
    $currentDependencies = (Get-Content -LiteralPath $currentLock) -join "`n"
    if ($tagDependencies -ceq $currentDependencies) {
        . (Join-Path $PSScriptRoot 'runtime.ps1')
        $dependencyPrefix = $SpliceletPrefix
    } else {
        & (Join-Path $source 'scripts\prepare-sdk.ps1')
    }
    & (Join-Path $source 'scripts\package-portable.ps1') -DependencyPrefix $dependencyPrefix
    $packages = @(Get-ChildItem (Join-Path $source 'artifacts\portable') -Directory |
        Where-Object { $_.Name -eq 'Splicelet-win-x64' -or $_.Name -like 'Splicelet-Cpp-win-x64-*' })
    if ($packages.Count -ne 1) { throw "Expected one portable built from $($baseline.Tag)." }
    $PortablePath = $packages[0].FullName
}

$PortablePath = (Resolve-Path -LiteralPath $PortablePath).Path
$info = Get-Content -LiteralPath (Join-Path $PortablePath 'build_info.json') -Raw | ConvertFrom-Json
if ($info.version -ne $baseline.Version -or
    (-not $restored -and ($info.commit -ne $baseline.Commit -or $info.modified -ne $false))) {
    throw "The portable build does not match clean release $($baseline.Tag)."
}
$executable = 'splicelet.exe'
if (-not (Test-Path -LiteralPath (Join-Path $PortablePath $executable) -PathType Leaf)) {
    $executable = 'splicelet-cpp.exe'
}
foreach ($required in $executable, 'ffmpeg.exe', 'qt.conf', 'plugins\platforms\qwindows.dll') {
    if (-not (Test-Path -LiteralPath (Join-Path $PortablePath $required) -PathType Leaf)) {
        throw "The portable is missing '$required'."
    }
}

$parent = Split-Path -Parent $baseline.Directory
$null = New-Item -ItemType Directory -Path $parent -Force
$stage = Join-Path $parent ('.stage-' + [guid]::NewGuid().ToString('N'))
$null = New-Item -ItemType Directory -Path $stage
$portable = Join-Path $stage 'portable'
Copy-Item -LiteralPath $PortablePath -Destination $portable -Recurse
@{
    tag = $baseline.Tag
    commit = $baseline.Commit
    version = $baseline.Version
    files = @(Get-BaselineFiles $portable)
} | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $stage 'manifest.json') -Encoding UTF8
Rename-Item -LiteralPath $stage -NewName $baseline.Tag
Write-Host "Frozen portable: $(Join-Path $baseline.Directory 'portable')"
