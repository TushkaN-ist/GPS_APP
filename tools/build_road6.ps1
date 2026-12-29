#requires -Version 7.2
# Reproduce the six independent exports from the local .osm.pbf snapshots.
# Keep the WLD1 source folders for regenerating timetable and border data.
param(
    [ValidateRange(1,3)][int]$JobsAtOnce=3,
    [switch]$WithoutSchedules
)
$ErrorActionPreference='Stop'
$oldThreads=$env:OMP_NUM_THREADS
Push-Location (Split-Path -Parent $PSScriptRoot)
try {
    if (Test-Path -LiteralPath "build/road6/GPS_APP/maps") {throw "Use a fresh build/road6 directory to avoid mixing map revisions"}
    $base=(New-Item -ItemType Directory -Force "build/road6").FullName
    $game=(New-Item -ItemType Directory -Force "$base/stage/GPS_VEC").FullName
    New-Item -ItemType Directory -Force "$game/maps","$base/GPS_APP/maps","$base/GPS_APP/links" | Out-Null
    if (!(Test-Path -LiteralPath "$game/EBOOT.PBP")) {Copy-Item -LiteralPath 'Vector/GPS_VEC/EBOOT.PBP' -Destination "$game/EBOOT.PBP"}
    $jobs=@(
    @{id='moscow';title='Москва и область';center=@(55.752,37.619);sources=@('moscow','moscow_oblast')},
    @{id='samara';title='Самарская область';center=@(53.508,49.420);sources=@('samara')},
    @{id='ulyanovsk';title='Ульяновская область';center=@(54.316,48.397);sources=@('ulyanovsk')},
    @{id='penza';title='Пензенская область';center=@(53.194,45.018);sources=@('penza')},
    @{id='ryazan';title='Рязанская область';center=@(54.628,39.738);sources=@('ryazan')},
    @{id='mordovia';title='Мордовия';center=@(54.184,45.182);sources=@('mordovia')})
    $engine=(Get-Item 'Exporter/engine/map_export.exe').FullName
    foreach ($j in $jobs) {
       $paths=@(foreach($p in $j.sources){(Get-Item -LiteralPath "data/osm/$p.osm.pbf").FullName})
       $job=@{name=$j.title;inputs=$paths;output=$game;container=$false;center=$j.center}
       $job | ConvertTo-Json | Set-Content -LiteralPath "$base/$($j.id).json" -Encoding utf8NoBOM
    }

    $env:OMP_NUM_THREADS='3'
    $failed=@($jobs | ForEach-Object -Parallel {
     $ErrorActionPreference='Stop'
     $id=$_.id
     $folder="$using:game/maps/osm-$id"
     if (Test-Path -LiteralPath "$folder/map.bin"){return}
     $log="$using:base/$id.log"
     & $using:engine --config "$using:base/$id.json" *> $log
     if ($LASTEXITCODE) { "$id failed";return }
     $result=(Get-Content -LiteralPath $log -Tail 1) -replace '^RESULT ',''
     if (!(Test-Path -LiteralPath "$result/map.bin") -or !([IO.Path]::GetFullPath($result)).StartsWith("$using:game\maps\osm-")) { "$id bad result $result";return }
     if ([IO.Path]::GetFullPath($result) -ne [IO.Path]::GetFullPath($folder)) { Rename-Item -LiteralPath $result -NewName "osm-$id" }
    } -ThrottleLimit $JobsAtOnce)
    if($failed.Count){throw "$failed"}
    Get-ChildItem -LiteralPath "$game/maps" | Select-Object Name
    $manifest="$base/manifest.tsv"; $cache="$base/cache"; $pairs="$base/pairs.bin"; $candidates="$base/candidates.tsv"
    $rows=foreach($j in $jobs){foreach($p in $j.sources){[pscustomobject]@{network="osm-$($j.id)";file=(Get-Item -LiteralPath "data/osm/$p.osm.pbf").FullName}}}
    $rows | Export-Csv -LiteralPath $manifest -Encoding utf8NoBOM -NoTypeInformation -UseQuotes Never -Delimiter ([char]9)
    $failed=@(0..($rows.Count-1) | ForEach-Object -Parallel {
     $id=$_
     $log=& $using:engine border_nodes scan $using:manifest $using:cache $id
     if ($LASTEXITCODE) {"$id $log"} else { Write-Host $log }
    } -ThrottleLimit $JobsAtOnce)
    if ($failed.Count){throw "$failed"}
    & $engine border_nodes join $manifest $cache $pairs
    if ($LASTEXITCODE){throw 'join'}
    & $engine border_nodes pick $manifest $pairs $candidates > "$base/summary.tsv"
    if ($LASTEXITCODE){throw 'pick'}
    Get-Content "$base/summary.tsv" -Tail 10
    $links="$base/network/links"
    New-Item -ItemType Directory -Force $links | Out-Null
    & $engine border_graph "$base/stage/GPS_VEC" "$base/candidates.tsv" $links --batch 5 All '1,2,4' '0,1,2,3,4,5,6,7'
    if ($LASTEXITCODE) {throw 'Failed to build the border graphs'}
    if (@(Get-ChildItem -LiteralPath $links -File -Recurse -Filter 'borders*.bin').Count -ne 48) {throw 'Incomplete profiles'}
    Copy-Item -LiteralPath 'docs/BORDERS-LICENSE.txt' -Destination $links -Force
    $index="$base/GPS_APP/links/borders.gpsmap"
    & $engine pack "$base/network" $index
    if ($LASTEXITCODE) {throw 'Failed to package the border graphs'}
    & $engine verify $index
    if ($LASTEXITCODE) {throw 'Bad border graph container'}
    $ids=$jobs.id
    $stage="$base/stage/GPS_VEC/maps"
    $dest="$base/GPS_APP/maps"
    $engine=(Get-Item 'Exporter/engine/map_export.exe').FullName
    foreach ($id in $ids) {
     $target="$dest/osm-$id.gpsmap"
     & $engine pack "$stage/osm-$id" $target
     if ($LASTEXITCODE) {throw "pack $id"}
     & $engine verify $target
     if ($LASTEXITCODE) {throw "verify $id"}
     Get-Item -LiteralPath $target | Select-Object Name,Length
    }
    if (!$WithoutSchedules) {
        & ./tools/build_moscow_region_schedule.ps1 -Package 'build/road6/GPS_APP/maps/osm-moscow.gpsdata'
    }
    Write-Host 'Regional map and link files are in build/road6/GPS_APP.'
} finally {
    $env:OMP_NUM_THREADS=$oldThreads
    Pop-Location
}
