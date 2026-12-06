param([Parameter(Mandatory = $true)][string]$SourcePrefix)

$ErrorActionPreference = 'Stop'
$source = (Resolve-Path -LiteralPath $SourcePrefix).Path
$artifacts = Join-Path $PSScriptRoot '..\artifacts'
$null = New-Item -ItemType Directory -Path $artifacts -Force
$artifacts = (Resolve-Path -LiteralPath $artifacts).Path
$destination = Join-Path $artifacts 'sdk'
if (Test-Path -LiteralPath $destination) { throw "An SDK already exists at '$destination'." }
foreach ($required in 'lib\avformat.lib', 'bin\Qt6Core.dll', 'bin\ffmpeg.exe', 'lib\qt6\qmlimportscanner.exe') {
    if (-not (Test-Path -LiteralPath (Join-Path $source $required) -PathType Leaf)) {
        throw "The input Qt/FFmpeg SDK is missing '$required'."
    }
}
$stage = Join-Path $artifacts ('.sdk-' + [guid]::NewGuid().ToString('N'))
$library = Join-Path $stage 'Library'

function Copy-SdkFiles([string]$Directory, [string[]]$Options) {
    & robocopy (Join-Path $source $Directory) (Join-Path $library $Directory) @Options /XJ /R:1 /W:1 /NJH /NJS /NFL /NDL /NP
    if ($LASTEXITCODE -ge 8) { throw "Could not copy '$Directory' from '$source'." }
}

Copy-SdkFiles 'bin' @('*.dll', 'ffmpeg.exe', 'ffprobe.exe', 'windeployqt6.exe', 'qtpaths6.exe',
    '/XF', '*python*', '*pyside*', '*shiboken*')
Copy-SdkFiles 'include' @('/E')
Copy-SdkFiles 'lib' @('*.lib')
Copy-SdkFiles 'lib\cmake' @('/E')
Copy-SdkFiles 'lib\qt6' @('/E', '/XF', '*.pdb', '*.py', '*.pyc', '/XD', '__pycache__')
Copy-SdkFiles 'share\qt6' @('/E')

# Qt's conda build splits tools and libraries across two bin directories.
# Use paths relative to this SDK in place of the installed prefix.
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
Write-QtPaths 'bin' '..'
Write-QtPaths 'lib\qt6' '../..'
Write-QtPaths 'lib\qt6\bin' '../../..'
Copy-Item -LiteralPath (Join-Path $library 'lib\qt6\qmlimportscanner.exe') -Destination (Join-Path $library 'bin')

# Publish only the completed SDK directory.
Rename-Item -LiteralPath $stage -NewName 'sdk'
Write-Host "Qt/FFmpeg SDK: $(Join-Path $destination 'Library')"
exit 0
