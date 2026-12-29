param([string]$Game='tests/fixtures')
$ErrorActionPreference = 'Stop'
Push-Location (Split-Path -Parent $PSScriptRoot)
try {
    New-Item -ItemType Directory -Force build/tests | Out-Null
    $exe = Join-Path (Get-Location) 'build/tests/test_journey.exe'
    $src = @(
        'src/psp/app/lang.c'
        'src/psp/map/catalog.c','src/psp/map/map.c','src/psp/map/map_io.c','src/psp/map/region_tiles.c','src/psp/map/vector.c'
        'src/psp/map/view.c','src/psp/map/captions.c'
        'src/psp/nav/journey.c','src/psp/nav/borders.c','src/psp/nav/route.c','src/psp/nav/region_route.c','src/psp/nav/nav.c'
        'src/psp/nav/reacquire.c','src/psp/nav/maneuver.c','src/psp/nav/heading.c'
        'src/psp/search/street_names.c','src/psp/search/translit.c','src/psp/search/address.c','src/psp/search/search.c'
        'src/psp/ui/font_ui.S','src/psp/ui/font.S','src/psp/ui/theme.c'
    )
    gcc -O2 -Wall -Wextra -Werror -std=c11 -Isrc/psp/include tests/test_journey.c @src -lz -lm -o $exe
    if ($LASTEXITCODE) {throw 'Could not compile journey tests'}
    Push-Location $Game
    try {
        & $exe
        if ($LASTEXITCODE) {throw 'Journey tests failed'}
    } finally {Pop-Location}
} finally {Pop-Location}
