param([string]$PspDev=$env:PSPDEV,
      [ValidateSet('App','Data','Atlas','Names','Package','Bench','All')][string]$Stage='App',
      [string]$MapTool)
$ErrorActionPreference='Stop'
Push-Location (Split-Path -Parent $PSScriptRoot)
try {
    if ($Stage -in 'Data','Names','Atlas','All' -and !$MapTool) { $MapTool = & "$PSScriptRoot/build_maps.ps1" }
    if ($Stage -in 'App','Package','All') {
        & "$PSScriptRoot/build_tools.ps1"
    }
    $regions=@('moscow','moscow_oblast','ryazan','mordovia','penza','ulyanovsk','samara')
    $game="Vector/GPS_VEC"
    $template="Exporter/template/GPS_VEC"
    $build="build/psp-vector"
    New-Item -ItemType Directory -Force "$game/links/m5",$template,build/vector | Out-Null
    if ($Stage -in 'App','Bench','All') {
        if ($PspDev) {
            $env:PSPDEV=$PspDev
            $env:PATH="$PspDev/bin;$env:PATH"
        }
        if ($Stage -eq 'Bench') {
            make -s BENCH=1
            if ($LASTEXITCODE) {throw 'Failed to build PSP benchmark'}
            return
        }
        make -s
        if ($LASTEXITCODE) {throw 'Failed to build PSP app'}
        & build/tools/GpsTools.exe lang
        if ($LASTEXITCODE) {throw 'Failed to generate English language template'}
        Copy-Item "$build/GPS_APP/EBOOT.PBP",assets/OFL.txt $game -Force
        Copy-Item "$build/GPS_APP/EBOOT.PBP",assets/OFL.txt,assets/VOICE-LICENSE.txt,assets/CC-BY-SA-3.0.txt $template -Force
        foreach ($target in $game,$template) {
            New-Item -ItemType Directory -Force "$target/languages" | Out-Null
            Copy-Item assets/en.ini "$target/languages/en.ini" -Force
            if ($target -eq $template -or !(Test-Path -LiteralPath "$target/voice_en.bin")) {
                Copy-Item assets/voice_en.bin "$target/voice_en.bin" -Force
            }
        }
        Copy-Item assets/voice_public.bin "$template/voice_ru.bin" -Force
        if (!(Test-Path -LiteralPath "$game/voice_ru.bin")) {
            Copy-Item assets/voice_public.bin "$game/voice_ru.bin"
            Copy-Item assets/VOICE-LICENSE.txt,assets/CC-BY-SA-3.0.txt $game
        }
    }
    if ($Stage -in 'Data','All') {
        & $MapTool vector_data
        if ($LASTEXITCODE) {throw 'Failed to create region descriptors'}
    }
    if ($Stage -in 'Atlas','All') {
        gcc -Isrc/psp/include -O3 -fopenmp -c src/psp/map/vector.c -o build/vector/vector.o
        if ($LASTEXITCODE) {throw 'Failed to build rasterizer'}
        gcc -c src/psp/ui/font.S -o build/vector/font.o
        if ($LASTEXITCODE) {throw 'Failed to build font data'}
        g++ -std=c++17 -O3 -fopenmp -static src/maps/native/vector_tiles.cpp build/vector/vector.o build/vector/font.o -lz -o build/vector/vector_tiles.exe
        if ($LASTEXITCODE) {throw 'Failed to build vector compiler'}
        New-Item -ItemType Directory -Force build/geometry | Out-Null
        $geo=foreach ($name in $regions) {
            $inputFile=Get-Item -LiteralPath "data/osm/$name.osm.pbf"
            $path="build/geometry/$name.osm.geo"
            if (!(Test-Path -LiteralPath $path) -or
                (Get-Item -LiteralPath $path).LastWriteTimeUtc -lt $inputFile.LastWriteTimeUtc) {
                & $MapTool region_tiles --work build/geometry $inputFile.FullName | Out-Host
                if ($LASTEXITCODE) {throw "Geometry extraction failed for $name"}
            }
            $path
        }
        & build/vector/vector_tiles.exe --center 54.4 43.5 "build/vector/atlas.tmp" @geo
        if ($LASTEXITCODE) {throw 'Failed to generate vector atlas'}
        Move-Item -LiteralPath 'build/vector/atlas.tmp' -Destination "$game/links/m5/tiles.bin" -Force
        Move-Item -LiteralPath 'build/vector/atlas.tmp.lbl' -Destination "$game/links/m5/tiles.lbl" -Force
    }
    if ($Stage -in 'Names','Atlas','All') {
        $inputs=foreach ($name in $regions) {
            "data/osm/$name.osm.pbf"
        }
        & $MapTool street_names --out "$game/links/m5/tiles.nam" @inputs
        if ($LASTEXITCODE) {throw 'Failed to build localized names'}
        & $MapTool region_tiles --tracks "$game/links/m5/tiles.trk" --center 54.4 43.5 @inputs
        if ($LASTEXITCODE) {throw 'Failed to build railway tracks'}
    }
    if ($Stage -in 'Package','All') {
        & build/tools/GpsTools.exe package
        if ($LASTEXITCODE) {throw 'Packaging failed'}
    }
} finally { Pop-Location }
