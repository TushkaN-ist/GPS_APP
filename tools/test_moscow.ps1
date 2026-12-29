param([string]$Game = 'tests/fixtures/maps/moscow', [switch]$AllTiles, [switch]$Sample,
      [string]$AddressIndex)
$ErrorActionPreference = 'Stop'
if ($AddressIndex) { $AddressIndex = (Resolve-Path -LiteralPath $AddressIndex).Path }
Push-Location (Split-Path -Parent $PSScriptRoot)
try {
    New-Item -ItemType Directory -Force build/tests | Out-Null
    $maps = @(
        'src/psp/map/map.c','src/psp/map/map_io.c','src/psp/nav/route.c','src/psp/nav/region_route.c'
        'src/psp/map/region_tiles.c','src/psp/map/vector.c','src/psp/ui/font.S'
    )
    $address = $maps + @(
        'src/psp/search/address.c','src/psp/search/search.c','src/psp/app/lang.c'
        'src/psp/search/street_names.c','src/psp/search/translit.c','src/psp/ui/font_ui.S'
    )
    $sources = [ordered]@{
        region = $address + @(
            'src/psp/nav/nav.c','src/psp/nav/reacquire.c','src/psp/nav/maneuver.c','src/psp/nav/heading.c'
            'src/psp/map/view.c','src/psp/map/captions.c','src/psp/ui/theme.c'
        )
        region_tiles = $maps
        region_addresses = $address
    }
    foreach ($name in $sources.Keys) {
        $path = Join-Path (Get-Location) "build/tests/test_$name.exe"
        $files = $sources[$name]
        gcc -std=c11 -O2 -Wall -Wextra -Werror -Isrc/psp/include "tests/test_$name.c" @files -lz -lm -o $path
        if ($LASTEXITCODE) {throw "Could not compile $name"}
        Push-Location $Game
        try {
            if ($name -eq 'region_tiles' -and $AllTiles) {& $path --all}
            elseif ($name -eq 'region') {
                $options = @()
                if ($Sample) { $options += '--sample' }
                if ($AddressIndex) { $options += $AddressIndex }
                & $path @options
            }
            elseif ($name -eq 'region_addresses' -and $AddressIndex) {& $path $AddressIndex --conflicts}
            elseif ($name -eq 'region_addresses') {& $path addresses.bin}
            else {& $path}
            if ($LASTEXITCODE) {throw "Failed test_$name"}
        } finally {Pop-Location}
    }
} finally {Pop-Location}
