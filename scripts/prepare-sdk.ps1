param([string]$CondaPython)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
$condaRoot = Join-Path $root 'artifacts\conda'
$prefix = Join-Path $condaRoot 'splicelet-cpp'
$library = Join-Path $prefix 'Library'
$lock = Join-Path $PSScriptRoot 'sdk-win-64.lock'
$lockHash = (Get-FileHash -LiteralPath $lock).Hash
$state = Join-Path $prefix 'conda-meta\splicelet-sdk-lock.sha256'

function Find-CondaPython {
    if ($CondaPython) {
        return (Resolve-Path -LiteralPath $CondaPython).Path
    }
    $candidates = @($env:CONDA_PYTHON_EXE)
    $executables = @($env:CONDA_EXE)
    $executables += Get-Command conda.exe, conda.bat -CommandType Application -ErrorAction SilentlyContinue |
        Select-Object -ExpandProperty Source
    foreach ($executable in $executables) {
        if ($executable) {
            $directory = Split-Path -Parent $executable
            $candidates += Join-Path (Split-Path -Parent $directory) 'python.exe'
        }
    }
    foreach ($directory in $env:USERPROFILE, $env:LOCALAPPDATA, $env:ProgramData) {
        if ($directory) {
            foreach ($name in 'miniforge3', 'miniconda3', 'anaconda3') {
                $candidates += Join-Path $directory "$name\python.exe"
            }
        }
    }
    foreach ($candidate in $candidates) {
        if ($candidate -and (Test-Path -LiteralPath $candidate -PathType Leaf)) {
            return (Resolve-Path -LiteralPath $candidate).Path
        }
    }
    throw 'Conda was not found. Use -CondaPython with python.exe from an existing Conda installation.'
}

# Qt's conda build splits host tools and DLLs across two bin directories.
# windeployqt needs Binaries to point at the DLLs and qmlimportscanner.
function Write-QtPaths([string]$Directory, [string]$RelativePrefix) {
    @"
[Paths]
Prefix = $RelativePrefix
Headers = include/qt6
Libraries = lib
LibraryExecutables = lib/qt6
Binaries = bin
Plugins = lib/qt6/plugins
QmlImports = lib/qt6/qml
ArchData = lib/qt6
Data = share/qt6
Translations = share/qt6/translations
HostData = lib/qt6
HostBinaries = lib/qt6/bin
HostLibraryExecutables = lib/qt6
HostLibraries = lib
"@ | Set-Content -LiteralPath (Join-Path $library "$Directory\qt6.conf") -Encoding Ascii
}

function Assert-SdkFiles {
    foreach ($required in 'lib\avformat.lib', 'bin\Qt6Core.dll', 'bin\ffmpeg.exe',
        'bin\windeployqt6.exe', 'bin\qtpaths6.exe', 'bin\qmlimportscanner.exe') {
        if (-not (Test-Path -LiteralPath (Join-Path $library $required) -PathType Leaf)) {
            throw "The Conda SDK is missing '$required'. Move '$prefix' aside and run setup again."
        }
    }
}

$null = New-Item -ItemType Directory -Path $condaRoot -Force
$setupLock = [IO.File]::Open((Join-Path $condaRoot 'setup.lock'), 'OpenOrCreate', 'ReadWrite', 'None')
try {
    if (Test-Path -LiteralPath $prefix) {
        if ((Test-Path -LiteralPath $state -PathType Leaf) -and
            (Get-Content -LiteralPath $state -Raw).Trim() -eq $lockHash) {
            Assert-SdkFiles
            Write-Host "Qt/FFmpeg SDK already prepared: $library"
            return
        }
        throw "Move the existing SDK environment at '$prefix' aside and run setup again."
    }

    $python = Find-CondaPython
    $version = & $python -B -m conda --version
    if ($LASTEXITCODE -or $version -notmatch '^conda (\d+\.\d+\.\d+)' -or
        [version]$Matches[1] -lt [version]'24.9.0') {
        throw 'Conda 24.9.0 or later is required to verify SHA-256 in explicit lock files.'
    }
    $variables = @{
        CONDA_PKGS_DIRS = Join-Path $condaRoot 'pkgs'
        CONDA_ENVS_PATH = $condaRoot
        CONDA_REGISTER_ENVS = 'false'
        CONDA_NUMBER_CHANNEL_NOTICES = '0'
        PYTHONDONTWRITEBYTECODE = '1'
    }
    $previous = @{}
    try {
        foreach ($name in $variables.Keys) {
            $previous[$name] = [Environment]::GetEnvironmentVariable($name, 'Process')
            [Environment]::SetEnvironmentVariable($name, $variables[$name], 'Process')
        }
        $options = @('--yes', '--quiet', '--copy', '--no-default-packages', '--no-shortcuts')
        & $python -B -m conda create --prefix $prefix --file $lock --override-channels --channel conda-forge @options
        if ($LASTEXITCODE) { throw "Conda SDK setup failed ($LASTEXITCODE)." }
    } finally {
        foreach ($name in $previous.Keys) {
            [Environment]::SetEnvironmentVariable($name, $previous[$name], 'Process')
        }
    }

    Write-QtPaths 'bin' '..'
    Write-QtPaths 'lib\qt6' '../..'
    Write-QtPaths 'lib\qt6\bin' '../../..'
    Copy-Item -LiteralPath (Join-Path $library 'lib\qt6\qmlimportscanner.exe') -Destination (Join-Path $library 'bin')
    Assert-SdkFiles
    Set-Content -LiteralPath $state -Value $lockHash -Encoding Ascii
    Write-Host "Qt/FFmpeg SDK: $library"
} finally {
    $setupLock.Dispose()
}
