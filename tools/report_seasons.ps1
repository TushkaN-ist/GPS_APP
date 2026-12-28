#requires -Version 7.2
param([string]$Game='Russia/GPS_VEC',[string]$Work='build/winter')
$ErrorActionPreference='Stop'
Push-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
try {
    $out='docs/benchmarks'
    $result=@{}
    foreach ($season in 'summer','winter') {
        $base=if($season -eq 'summer'){'Лето'}else{'Зима'}
        foreach ($mode in 1,2,4) {
            $name=@{1='авто';2='пешком';4='велосипед'}[$mode]
            $seen=@{}
            foreach ($entry in Import-Csv "$Work/checked-$season/check$mode.tsv" -Delimiter ([char]9)) {
                $id=$entry.network
                if($seen.ContainsKey($id) -or $id -notmatch '^(m5|osm-[a-z0-9-]+)$'){throw "Unexpected network $id"}
                $seen[$id]=$true
                if(!$result.ContainsKey($id)){
                    $title=if($id -eq 'm5'){'М5'}else{(Get-Content "$Game/maps/$id/name.txt" -Raw -Encoding utf8).Trim()}
                    $result[$id]=[ordered]@{'Сеть'=$title;'ID'=$id}
                }
                $result[$id]["$base, $name, узлов"]=[int]$entry.ports
                $result[$id]["$base, $name, связаны с М5"]=[int]$entry.connected_both_directions
            }
            if($seen.Count -ne $result.Count){throw "Missing networks $season/$mode"}
        }
        Copy-Item "$Work/verify-$season.log" "$out/seasons-$season-021.txt" -Force
    }
    $result.Keys | Sort-Object | ForEach-Object { [pscustomobject]$result[$_] } |
        Export-Csv "$out/seasons-coverage-021.csv" -NoTypeInformation -Encoding utf8BOM -Delimiter ';'
} finally {Pop-Location}
