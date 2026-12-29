# Test all installed maps, or e.g. -Game Vector/GPS_VEC -Maps tolyatti,moscow
param([string]$Game='Russia/GPS_VEC',[Alias('Map')][string[]]$Maps,[switch]$Winter)
$ErrorActionPreference='Stop'
$PSNativeCommandUseErrorActionPreference=$false
Push-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
try {
    New-Item -ItemType Directory -Force build/tests | Out-Null
    $exe=Join-Path (Get-Location) 'build/tests/test_russia.exe'
    $src=@(
        'src/psp/app/lang.c'
        'src/psp/map/catalog.c','src/psp/map/map.c','src/psp/map/map_io.c','src/psp/map/region_tiles.c','src/psp/map/vector.c'
        'src/psp/nav/route.c','src/psp/nav/region_route.c','src/psp/nav/nav.c'
        'src/psp/nav/reacquire.c','src/psp/nav/maneuver.c','src/psp/nav/heading.c'
        'src/psp/search/street_names.c','src/psp/search/translit.c','src/psp/search/address.c','src/psp/search/search.c'
        'src/psp/ui/font.S'
    )
    gcc -O2 -Wall -Wextra -Werror -std=c11 -Isrc/psp/include tests/test_russia.c @src -lz -lm -o $exe
    if ($LASTEXITCODE) {throw 'Regional map test build failed'}
    Push-Location -LiteralPath $Game
    try {
        # Include incomplete installs that the PSP catalog skips if map.bin is missing.
        $paths=@(
            if ($Maps) {
                foreach ($name in ($Maps -split ',')) { "maps/$name/map.bin" }
            } else {
                if (Test-Path -LiteralPath 'map.bin' -PathType Leaf) { 'map.bin' }
                if (Test-Path -LiteralPath 'maps' -PathType Container) {
                    foreach ($dir in Get-ChildItem -LiteralPath 'maps' -Directory) {
                        if (!$dir.Name.StartsWith('.')) { "maps/$($dir.Name)/map.bin" }
                    }
                }
            }
        )
        if (!$paths.Count) {throw "No maps found in $Game"}
        if ($Winter) { $paths=@('--winter')+$paths }
        & $exe @paths
        if ($LASTEXITCODE) {throw "Regional map tests failed (rc=$LASTEXITCODE)"}
    } finally {Pop-Location}
} finally {Pop-Location}
