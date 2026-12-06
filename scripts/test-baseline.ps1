function Get-TestBaseline([string]$Root, [string]$Tag) {
    $pattern = '^v([0-9]+\.[0-9]+\.[0-9]+)-test-baseline$'
    if (-not $Tag) {
        $tags = git -C $Root tag --merged HEAD --list '*-test-baseline' --sort=-version:refname
        if ($LASTEXITCODE) { throw 'Could not list test baseline tags.' }
        $Tag = $tags | Where-Object { $_ -match $pattern } | Select-Object -First 1
    }
    if ($Tag -notmatch $pattern) { throw 'Specify a test baseline tag of the form vX.Y.Z-test-baseline.' }
    $version = $Matches[1]
    $commit = git -C $Root rev-parse --verify "refs/tags/$Tag^{commit}"
    if ($LASTEXITCODE) { throw "Unknown test baseline tag '$Tag'." }
    [pscustomobject]@{
        Tag = $Tag
        Version = $version
        Commit = $commit
        Directory = Join-Path $Root "artifacts\test-baselines\$Tag"
    }
}

function Get-BaselineFiles([string]$Directory) {
    foreach ($file in (Get-ChildItem -LiteralPath $Directory -Recurse -File -Force | Sort-Object FullName)) {
        [pscustomobject]@{
            path = $file.FullName.Substring($Directory.Length + 1)
            sha256 = (Get-FileHash -LiteralPath $file.FullName).Hash
        }
    }
}

function Get-VerifiedBaselinePortable($Baseline) {
    $manifestPath = Join-Path $Baseline.Directory 'manifest.json'
    $portable = Join-Path $Baseline.Directory 'portable'
    if (-not (Test-Path -LiteralPath $manifestPath -PathType Leaf)) {
        throw "Baseline $($Baseline.Tag) is missing. Run scripts/prepare-test-baseline.ps1 -BaselineTag $($Baseline.Tag)."
    }
    $manifest = Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json
    if ($manifest.tag -ne $Baseline.Tag -or $manifest.commit -ne $Baseline.Commit) {
        throw "Baseline manifest does not match $($Baseline.Tag)."
    }
    $files = @(Get-BaselineFiles $portable)
    if (Compare-Object @($manifest.files) $files -Property path, sha256) {
        throw "Baseline portable files differ from their manifest at '$portable'."
    }
    return $portable
}
