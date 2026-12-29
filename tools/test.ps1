$ErrorActionPreference = 'Stop'
Push-Location (Split-Path -Parent $PSScriptRoot)
try {
    & "$PSScriptRoot/test_tools.ps1"
    New-Item -ItemType Directory -Force build/tests/season-files/winter | Out-Null
    New-Item -ItemType Directory -Force build/tests/transfers | Out-Null
    New-Item -ItemType Directory -Force build/tests/parking-graph | Out-Null
    $maps = @(
        'src/psp/map/map.c','src/psp/map/map_io.c','src/psp/nav/route.c','src/psp/nav/region_route.c'
        'src/psp/map/region_tiles.c','src/psp/map/vector.c','src/psp/ui/font.S'
    )
    $names = @('src/psp/search/street_names.c','src/psp/search/translit.c','src/psp/app/lang.c')
    $common = $maps + @('src/psp/nav/nav.c','src/psp/nav/reacquire.c','src/psp/nav/maneuver.c','src/psp/nav/heading.c')
    $view = @(
        'src/psp/map/view.c','src/psp/ui/theme.c','src/psp/map/captions.c','src/psp/map/vector.c'
        'src/psp/ui/font.S','src/psp/ui/font_ui.S','tests/stub_tiles.c'
    )
    $sources = [ordered]@{
        gpsmap = @()
        input = @('src/psp/app/input.c')
        translit = @('src/psp/search/translit.c')
        caption_names = @('src/psp/map/captions.c','src/psp/map/vector.c','src/psp/ui/font.S','src/psp/ui/font_ui.S')
        address_alias = @('src/psp/search/address.c','src/psp/map/map_io.c')
        street_names = $maps + $names + @('src/psp/search/address.c','src/psp/search/search.c')
        seasons = $maps
        transfers = $common
        rail_closures = @($common | Where-Object { $_ -ne 'src/psp/nav/region_route.c' }) + @('src/psp/app/lang.c')
        route = $maps
        nav = $common
        parking_graph = $common
        tracking = $common
        free_map = $common
        gps_sky = @()
        reacquire = @('src/psp/nav/reacquire.c')
        follow = $common
        settings = $maps + @('src/psp/app/settings.c','src/psp/app/lang.c')
        settings_io = $maps + @('src/psp/app/lang.c')
        lang = $maps + @('src/psp/app/lang.c','src/psp/app/settings.c')
        font = @('src/psp/ui/draw.c','src/psp/ui/font.S','src/psp/ui/font_ui.S')
        places = @('src/psp/search/places.c')
        saved = $maps + @('src/psp/search/address.c','src/psp/search/search.c','src/psp/search/places.c','src/psp/search/saved.c') + $names
        coordinate = $maps + @('src/psp/ui/coordinate_panel.c','src/psp/ui/draw.c','src/psp/ui/font_ui.S','src/psp/app/lang.c')
        solar = @('src/psp/ui/solar.c')
        gps_cache = @('src/psp/gps/gps_cache.c')
        receiver = @('src/psp/gps/gps.c','src/psp/gps/gps_aid.c','src/psp/app/standby.c')
        standby = $common + @('src/psp/gps/receiver.c','src/psp/app/standby.c')
        reopen = $maps + @('src/psp/search/address.c')
        player = @('src/psp/audio/player.c')
        heading = $common
        view = $view
        theme = $view
        captions = $maps + @('src/psp/map/view.c','src/psp/ui/theme.c','src/psp/map/captions.c','src/psp/ui/font_ui.S') + $names
        vector = @('src/psp/map/vector.c','src/psp/ui/font.S')
        tracks = @('src/psp/map/map_io.c','src/psp/map/region_tiles.c','src/psp/map/vector.c','src/psp/ui/font.S')
        maneuver = $common
        voice = $common + @('src/psp/audio/voice.c')
        address = @('src/psp/search/address.c','src/psp/map/map_io.c')
        search = $common + @('src/psp/search/address.c','src/psp/search/search.c') + $names
    }
    foreach ($name in $sources.Keys) {
        $path = "build/tests/test_$name.exe"
        $files = $sources[$name]
        $includes = @('-Isrc/psp/include')
        if ($name -in 'receiver','player','settings_io','input') { $includes += '-Itests/psp_stub' }
        gcc -std=c11 -O2 -Wall -Wextra -Werror @includes "tests/test_$name.c" @files -lz -lm -o $path
        if ($LASTEXITCODE) {throw "Could not compile $name"}
        if ($name -eq 'address') { & $path tests/fixtures/maps/tolyatti/addresses.bin tests/fixtures/maps/tolyatti/map.bin }
        else { & $path }
        if ($LASTEXITCODE) {throw "Failed test_$name"}
    }
    & "$PSScriptRoot/test_engine.ps1"
} finally {
    Pop-Location
}
