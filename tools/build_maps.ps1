# Compile the map subcommands directly from the working tree. These run without
# the published GUI, the PSP template or the Windows distribution.
$ErrorActionPreference = 'Stop'
Push-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
try {
    dotnet build src/maps/MapExport.csproj -c Release --artifacts-path build/dotnet | Out-Host
    if ($LASTEXITCODE) {throw 'Failed to build map tools'}
    (Resolve-Path -LiteralPath 'build/dotnet/bin/MapExport/release_win-x64/map_export.exe').Path
} finally { Pop-Location }
