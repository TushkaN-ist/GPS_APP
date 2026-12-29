param([string]$Game='tests/fixtures',[string]$ExtraMap)
$ErrorActionPreference = 'Stop'
Push-Location (Split-Path -Parent $PSScriptRoot)
try {
    New-Item -ItemType Directory -Force build/tests | Out-Null
    $exe = Join-Path (Get-Location) 'build/tests/test_catalog.exe'
    $src = @(
        'src/psp/app/lang.c'
        'src/psp/map/catalog.c','src/psp/map/map.c','src/psp/map/map_io.c','src/psp/map/region_tiles.c','src/psp/map/vector.c'
        'src/psp/map/view.c','src/psp/map/captions.c'
        'src/psp/nav/route.c','src/psp/nav/region_route.c','src/psp/nav/nav.c','src/psp/nav/reacquire.c'
        'src/psp/nav/maneuver.c','src/psp/nav/heading.c'
        'src/psp/search/street_names.c','src/psp/search/translit.c','src/psp/search/address.c','src/psp/search/search.c'
        'src/psp/ui/font_ui.S','src/psp/ui/font.S','src/psp/ui/theme.c'
        'src/psp/ui/draw.c','src/psp/ui/map_menu.c'
    )
    gcc -O2 -Wall -Wextra -Werror -std=c11 -Isrc/psp/include tests/test_catalog.c @src -lz -lm -o $exe
    if ($LASTEXITCODE) {throw 'Could not compile catalog tests'}
    Push-Location $Game
    try {
        & $exe
        if ($LASTEXITCODE) {throw 'Map switching failed'}
        if ($ExtraMap) {
            & $exe "maps/$ExtraMap/map.bin"
            if ($LASTEXITCODE) {throw 'Additional map failed'}
        }
        $city = (Resolve-Path 'maps/tolyatti/map.bin').Path
        $region = (Resolve-Path 'maps/moscow/map.bin').Path
    } finally {Pop-Location}
    $temp = Join-Path (Get-Location) "build/tests/catalog-$([guid]::NewGuid().ToString('N'))"
    New-Item -ItemType Directory -Path "$temp/maps" -Force | Out-Null
    Push-Location $temp
    try {
        & $exe --empty
        if ($LASTEXITCODE) {throw 'Empty maps directory failed'}
        # A local copy and hard links keep fixtures small without modifying real maps.
        Copy-Item -LiteralPath $city -Destination 'city.bin'
        $copy = (Resolve-Path 'city.bin').Path
        # 92 complete descriptors and two broken packs give 23 full pages
        # and a final partial page in the 94-map catalog.
        foreach ($i in 0..91) {
            New-Item -ItemType Directory -Path "maps/pack$i" | Out-Null
            New-Item -ItemType HardLink -Path "maps/pack$i/map.bin" -Target $copy | Out-Null
        }
        Set-Content -Encoding utf8 -Path maps/pack3/name.txt -Value 'B'
        Set-Content -Encoding utf8 -Path maps/pack8/name.txt -Value 'A'
        Set-Content -Encoding utf8 -Path maps/pack9/name.txt -Value ('C'*95)
        New-Item -ItemType Directory -Path maps/broken,maps/partial,maps/ignored | Out-Null
        Set-Content -Encoding ascii -Path maps/broken/map.bin -Value 'bad'
        Copy-Item -LiteralPath $region -Destination 'maps/partial/map.bin'
        & $exe --fixtures
        if ($LASTEXITCODE) {throw 'Map discovery and damaged package tests failed'}
    } finally {
        Pop-Location
        if ((Split-Path -Parent $temp) -eq (Resolve-Path 'build/tests').Path -and
            (Split-Path -Leaf $temp) -match '^catalog-[a-f0-9]{32}$') {
            Remove-Item -LiteralPath $temp -Recurse -Force
        }
    }
} finally {Pop-Location}
