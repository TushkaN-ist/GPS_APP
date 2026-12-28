# Build the Samara road network and atlas on the PC. No PSP compiler needed.
param(
    [string]$MapTool,
    [string]$Pbf = 'data/osm/samara.osm.pbf',
    [switch]$SkipTools
)
$ErrorActionPreference = 'Stop'
function Invoke-LinkTool {
    param([string]$Program, [string[]]$Arguments)
    & $Program @Arguments
    if ($LASTEXITCODE) {throw "$Program exited with $LASTEXITCODE"}
}

Push-Location (Split-Path -Parent $PSScriptRoot)
try {
    if (!$MapTool) { $MapTool = & "$PSScriptRoot/build_maps.ps1" }
    $game = 'tests/fixtures'
    $dest = "$game/links/samara"
    $work = 'build/samara'
    $stage = "$work/link-$([guid]::NewGuid().ToString('N'))"
    $center = @('--center','53.2','50.1')
    foreach ($path in @($Pbf,"$game/maps/tolyatti/map.bin","$game/maps/syzran/map.bin")) {
        if (!(Test-Path -LiteralPath $path -PathType Leaf)) {throw "Missing $path (see docs/BUILD.md)"}
    }
    # Reuse the pinned RoutingKit build and shared regional renderer.
    if (!$SkipTools) {
        & "$PSScriptRoot/region.ps1" -Stage Tools
    }
    New-Item -ItemType Directory -Force $stage | Out-Null
    Invoke-LinkTool $MapTool (@('link_header','--input',$Pbf,'--out',$stage) + $center)
    Invoke-LinkTool $MapTool (@('region_graph','--max-segment','300','--out',"$work/roads") + $center + @($Pbf))
    foreach ($mode in '1','2','4') {
        Invoke-LinkTool 'build/moscow/region_ch.exe' @("$work/roads/raw.bin",$mode,"$stage/roads$mode.bin")
    }
    Invoke-LinkTool $MapTool @('region_tiles',$Pbf,'--work',"$work/tiles")
    $geometry = [System.IO.Path]::GetFileNameWithoutExtension($Pbf) + '.geo'
    Invoke-LinkTool 'build/moscow/region_tiles.exe' ($center + @("$stage/tiles.bin","$work/tiles/$geometry"))

    # Publish only after every converter has succeeded. Leave unrelated packs alone.
    New-Item -ItemType Directory -Force $dest | Out-Null
    foreach ($file in 'roads1.bin','roads2.bin','roads4.bin','tiles.bin','MAP-LICENSE.txt','map.bin') {
        Move-Item -LiteralPath "$stage/$file" -Destination "$dest/$file" -Force
    }
    Remove-Item -LiteralPath $stage
} finally { Pop-Location }
