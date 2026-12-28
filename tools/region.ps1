# Build the regional databases from two local OSM extracts. PC tools only.
param(
    [ValidateSet('All','Tools','Roads','Tiles','Addresses')]
    [string]$Stage = 'All',
    [string]$MapTool
)
$ErrorActionPreference = 'Stop'
function Invoke-RegionCommand {
    param([string]$Program, [string[]]$Arguments)
    & $Program @Arguments
    if ($LASTEXITCODE) {throw "$Program exited with $LASTEXITCODE"}
}
Push-Location (Split-Path -Parent $PSScriptRoot)
try {
    if ($Stage -ne 'Tools' -and !$MapTool) { $MapTool = & "$PSScriptRoot/build_maps.ps1" }
    $game = 'tests/fixtures/maps/moscow'
    $work = 'build/moscow'
    $pbf = @('data/osm/moscow.osm.pbf','data/osm/moscow_oblast.osm.pbf')
    $rk = '.local/RoutingKit'
    New-Item -ItemType Directory -Force $game,$work,'.local' | Out-Null
    if ($Stage -ne 'Tools') {
        foreach ($inputFile in $pbf) {
            if (!(Test-Path -LiteralPath $inputFile)) {throw "Missing $inputFile (see README.md)"}
        }
    }
    if ($Stage -in 'All','Tools','Roads') {
        $revision = 'a413c4647b4c0663d95e1f08ecedc011689ea6c0'
        if (!(Test-Path -LiteralPath $rk)) {
            Invoke-RegionCommand git @('clone','https://github.com/RoutingKit/RoutingKit.git',$rk)
            Invoke-RegionCommand git @('-C',$rk,'checkout','--detach',$revision)
        }
        if ((git -C $rk rev-parse HEAD) -ne $revision) {
            throw "Expected RoutingKit revision $revision in $rk"
        }
        $flags = @('-std=c++17','-O3','-march=native','-DNDEBUG','-DROUTING_KIT_NO_ALIGNED_ALLOC',"-I$rk/include")
        $objects = @()
        foreach ($unit in 'contraction_hierarchy','graph_util','timer','bit_vector','vector_io') {
            $obj = "$work/rr_$unit.o"
            Invoke-RegionCommand g++ ($flags + @('-c',"$rk/src/$unit.cpp",'-o',$obj))
            $objects += $obj
        }
        Invoke-RegionCommand g++ ($flags + @('src/maps/native/region_ch.cpp') + $objects + @('-o',"$work/region_ch.exe"))
    }
    if ($Stage -in 'All','Tools','Tiles') {
        Invoke-RegionCommand g++ @('-std=c++17','-O3','-fopenmp','src/maps/native/region_tiles.cpp','-lz','-o',"$work/region_tiles.exe")
    }
    if ($Stage -in 'All','Roads') {
        Invoke-RegionCommand $MapTool (@('region_graph','--out',$work) + $pbf)
        foreach ($mode in '1','2','4') {
            $file = "roads$mode.bin"
            Invoke-RegionCommand "$work/region_ch.exe" @("$work/raw.bin",$mode,"$work/$file")
        }
        Copy-Item "$work/roads1.bin","$work/roads2.bin","$work/roads4.bin" $game -Force
    }
    if ($Stage -in 'All','Tiles') {
        Invoke-RegionCommand $MapTool (@('region_tiles') + $pbf)
        # The renderer publishes its output by rename, so use a fresh destination.
        $output = "$work/atlas-$([guid]::NewGuid().ToString('N')).bin"
        Invoke-RegionCommand "$work/region_tiles.exe" @($output,'build/region/moscow.osm.geo','build/region/moscow_oblast.osm.geo')
        Move-Item -LiteralPath $output -Destination "$game/tiles.bin" -Force
    }
    if ($Stage -in 'All','Addresses') {
        Invoke-RegionCommand $MapTool (@('region_addresses') + $pbf)
    }
    if ($Stage -eq 'All') {
        Invoke-RegionCommand $MapTool @('region_header')
    }
} finally { Pop-Location }
