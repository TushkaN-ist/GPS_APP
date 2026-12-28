#requires -Version 7.2
# Read BorderVerify's decoded peer pairs, including restricted profiles.
param([string]$Work='build/international')
$ErrorActionPreference='Stop'
Push-Location (Split-Path -Parent $PSScriptRoot)
try {
    $out=(New-Item -ItemType Directory -Force docs/benchmarks/international-021).FullName
    $all=foreach ($season in 'Summer','Winter'){
        foreach($mask in 0..7){
            foreach($mode in 1,2,4){
                $dir="$Work/checked/$season/$mask"
                $rows=Import-Csv "$dir/pairs$mode.tsv" -Delimiter ([char]9)
                $pairs=@($rows | Where-Object { $_.a -match '^osm-(belarus|kazakhstan-)' -or $_.b -match '^osm-(belarus|kazakhstan-)' })
                if($pairs.Count -ne 18){throw "$dir mode $mode has $($pairs.Count) pairs"}
                foreach($p in $pairs){
                    $group=if($p.a -eq 'osm-belarus' -or $p.b -eq 'osm-belarus'){'BY-RU'}
                        elseif($p.a -like 'osm-kazakhstan-*' -and $p.b -like 'osm-kazakhstan-*'){'KZ-KZ'}
                        else{'KZ-RU'}
                    [pscustomobject]@{
                        season=$season;options=$mask;mode=$mode;pair=$group
                        a=$p.a;b=$p.b;links=[int]$p.links;round_trip=[int]$p.both_directions_from_root
                    }
                }
            }
        }
    }
    $all | Export-Csv "$out/nodes.tsv" -Delimiter ([char]9) -UseQuotes Never -Encoding utf8NoBOM
    $totals=foreach($g in $all|Group-Object season,options,mode,pair){
        $head=$g.Group[0]
        $ok=($g.Group|Measure-Object -Sum round_trip).Sum
        if (!$ok){throw "Disconnected $($g.Name)"}
        [pscustomobject]@{
            season=$head.season;options=$head.options;mode=$head.mode;pair=$head.pair
            links=($g.Group|Measure-Object -Sum links).Sum;round_trip=$ok
        }
    }
    $totals|Export-Csv "$out/coverage.tsv" -Delimiter ([char]9) -UseQuotes Never -Encoding utf8NoBOM
    foreach($season in 'summer','winter'){
        $regional="$Work/check-$season.log"
        if(Test-Path $regional){Copy-Item $regional "$out/maps-$season.txt"}
        $by="$Work/by/$(if($season -eq 'winter'){'routes-winter'}else{'routes'}).tsv"
        if(Test-Path $by){Copy-Item $by "$out/belarus-$season.tsv"}
    }
    $totals | Where-Object {$_.options -eq 0 -and $_.mode -eq 1} | Format-Table
}finally { Pop-Location }
