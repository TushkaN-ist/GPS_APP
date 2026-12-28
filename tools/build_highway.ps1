# Prepare shared M5 data for build_vector.ps1. The old raster is optional.
param(
    [ValidateSet('All','Tools','Atlas','Graph','Compress','Addresses','Headers')]
    [string]$Stage='All',
    [string]$MapTool
)
$ErrorActionPreference='Stop'
function Invoke-HighwayCommand {
    param([string]$Program,[string[]]$Arguments)
    & $Program @Arguments
    if ($LASTEXITCODE) {throw "$Program exited with $LASTEXITCODE"}
}
Push-Location (Split-Path -Parent $PSScriptRoot)
try {
    if ($Stage -notin 'Tools','Compress' -and !$MapTool) { $MapTool = & "$PSScriptRoot/build_maps.ps1" }
    $game='build/m5/data'
    $link="$game/links/m5"
    $work='build/m5'
    $names=@('moscow','moscow_oblast','ryazan','mordovia','penza','ulyanovsk','samara')
    $pbf=@($names | ForEach-Object {"data/osm/$_.osm.pbf"})
    $projection=@('--wide','--center','54.4','43.5')
    New-Item -ItemType Directory -Force $link,"$work/roads","$work/tiles" | Out-Null
    if ($Stage -in 'All','Tools') {
        & "$PSScriptRoot/region.ps1" -Stage Tools
        Invoke-HighwayCommand g++ @('-std=c++17','-O3','-fopenmp','src/maps/native/pack_roads.cpp','-lz','-o',"$work/pack_roads.exe")
        Invoke-HighwayCommand g++ @('-std=c++17','-O3','-static','-s','src/maps/native/road_options.cpp','-lz','-o',"$work/road_options.exe")
    }
    if ($Stage -in 'All','Headers') {
        Invoke-HighwayCommand $MapTool @('highway_data')
    }
    if ($Stage -in 'All','Addresses') {
        Invoke-HighwayCommand $MapTool @('highway_boundaries')
        Invoke-HighwayCommand $MapTool @('highway_addresses')
        # The two city overlays keep their GPS1 projections but need the same
        # current OSM snapshot and house matching rules as the Samara region.
        $boundaries = [ordered]@{ tolyatti = '1345135'; syzran = '1345143' }
        foreach ($city in $boundaries.Keys) {
            Invoke-HighwayCommand $MapTool @(
                'addresses','data/osm/samara.osm.pbf',
                '--map',"tests/fixtures/maps/$city/map.bin",
                '--boundary',$boundaries[$city],
                '--out',"$game/cities/$city/addresses.bin"
            )
        }
    }
    if ($Stage -eq 'Atlas') {
        Invoke-HighwayCommand $MapTool (@('region_tiles','--work',"$work/tiles")+$pbf)
        $geo=@($names | ForEach-Object {"$work/tiles/$_.osm.geo"})
        Invoke-HighwayCommand 'build/moscow/region_tiles.exe' ($projection+@("$work/tiles/atlas.bin")+$geo)
        Move-Item -LiteralPath "$work/tiles/atlas.bin" -Destination "$link/tiles.bin" -Force
    }
    if ($Stage -in 'All','Graph','Compress') {
        # Both seasons share toll/surface tags, transit and parking.
        # Cache them with the raw graphs for an offline Compress run.
        $tags="$work/roads/tags.raw"
        $transit="$work/roads/transit.bin"
        $parking="$work/roads/parking.bin"
        if ($Stage -ne 'Compress') {
            if (!(Test-Path -LiteralPath "$link/map.bin")) {
                Invoke-HighwayCommand $MapTool @('highway_data')
            }
            Invoke-HighwayCommand $MapTool (@('road_tags',"$link/map.bin","$tags.tmp")+$pbf)
            if (Test-Path -LiteralPath $transit) { Remove-Item -LiteralPath $transit }
            Invoke-HighwayCommand $MapTool (@('transit',"$link/map.bin",$transit)+$pbf)
            Invoke-HighwayCommand $MapTool (@('parking',"$link/map.bin",$parking)+$pbf)
            Move-Item -LiteralPath "$tags.tmp" -Destination $tags -Force
        } elseif (!(Test-Path -LiteralPath $tags -PathType Leaf)) {
            throw 'Missing M5 road tags. Run tools/build_highway.ps1 -Stage Graph first.'
        }
        $sizes=[uint32[]]::new(6)
        foreach ($season in 'summer','winter') {
            $flag=if ($season -eq 'summer') {'--no-winter'} else {'--winter'}
            $raw="$work/roads/$season"
            $target=if ($season -eq 'summer') {$link} else {"$link/winter"}
            New-Item -ItemType Directory -Force $raw,$target|Out-Null
            if ($Stage -ne 'Compress') {
                Invoke-HighwayCommand $MapTool (@('region_graph',$flag,'--max-segment','300','--out',$raw)+$projection+$pbf)
                foreach ($mode in 1,2,4) {
                    Invoke-HighwayCommand 'build/moscow/region_ch.exe' @('--wide',"$raw/raw.bin",$mode,"$raw/roads$mode.bin")
                }
            }
            if ($Stage -eq 'Graph'){continue}
            foreach ($mode in 1,2,4) {
                $file="roads$mode.bin"
                $options="opt$mode.bin"
                Invoke-HighwayCommand "$work/pack_roads.exe" @("$raw/$file","$raw/$file.tmp")
                $index=($mode -shr 1)
                $bytes=(Get-Item "$raw/$file.tmp").Length
                if ($bytes -lt 32 -or $bytes -gt [int]::MaxValue) { throw "Invalid MCZ2 size for $raw/$file.tmp" }
                if ($season -eq 'winter') {
                    if ($sizes[$index] -eq $bytes -and (Get-FileHash "$link/$file").Hash -eq (Get-FileHash "$raw/$file.tmp").Hash) {
                        Remove-Item -LiteralPath "$raw/$file.tmp"
                        foreach ($stale in "$target/$file","$target/$options") {
                            if (Test-Path -LiteralPath $stale) { Remove-Item -LiteralPath $stale }
                        }
                        continue
                    }
                    $index+=3
                }
                Invoke-HighwayCommand "$work/road_options.exe" @("$raw/$file.tmp",$tags,"$raw/$options.tmp","$raw/raw.bin")
                Move-Item -LiteralPath "$raw/$file.tmp" -Destination "$target/$file" -Force
                Move-Item -LiteralPath "$raw/$options.tmp" -Destination "$target/$options" -Force
                $sizes[$index]=$bytes
            }
        }
        if ($Stage -ne 'Graph') {
            if (Test-Path -LiteralPath $transit) {
                Copy-Item -LiteralPath $transit -Destination "$link/transit.bin" -Force
            } elseif (Test-Path -LiteralPath "$link/transit.bin") {
                Remove-Item -LiteralPath "$link/transit.bin"
            }
            if (Test-Path -LiteralPath $parking) {
                Copy-Item -LiteralPath $parking -Destination "$link/parking.bin" -Force
            }
            $writer=[IO.BinaryWriter]::new([IO.File]::Create((Join-Path $PWD "$link/seasons.bin")))
            try {
                $writer.Write([Text.Encoding]::ASCII.GetBytes('SEAS'))
                foreach($value in $sizes){$writer.Write($value)}
            } finally { $writer.Dispose() }
        }
    }
} finally {Pop-Location}
