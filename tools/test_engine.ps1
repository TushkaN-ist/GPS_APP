# Without -Engine run source-level checks, including the VoicePack command line.
# With -Engine test a packaged installation (the GUI does not need to be open).
param([string]$Engine)
$ErrorActionPreference = 'Stop'
if ($Engine) { $Engine = (Resolve-Path -LiteralPath $Engine).Path }
Push-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
try {
    dotnet build tests/maps/MapTests.csproj -c Release --artifacts-path build/dotnet
    if ($LASTEXITCODE) {throw 'Failed to compile map tests'}
    $options = @()
    if ($Engine) { $options = @('--engine', $Engine) }
    elseif (!(Test-Path -LiteralPath 'build/tools/VoicePack.exe')) { & "$PSScriptRoot/build_tools.ps1" }
    & build/dotnet/bin/MapTests/release_win-x64/MapTests.exe @options
    if ($LASTEXITCODE) {throw 'Map or voice tests failed'}
} finally { Pop-Location }
