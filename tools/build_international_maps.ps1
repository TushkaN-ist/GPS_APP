#requires -Version 7.2
# Reproduce the four 0.21 map folders for a fixed Geofabrik snapshot.
param([switch]$Download,[string]$Work='build/international',
      [string]$Engine='Exporter/engine/map_export.exe')
$ErrorActionPreference='Stop'
Push-Location (Split-Path -Parent $PSScriptRoot)
try {
    $bin=(Get-Item -LiteralPath $Engine).FullName
    $dir=(New-Item -ItemType Directory -Force data/osm/international).FullName
    $work=(New-Item -ItemType Directory -Force $Work).FullName
    foreach ($row in Import-Csv data/international.tsv -Delimiter ([char]9)) {
        if ($row.country -notin 'by','kz' -or $row.file -notin 'belarus.osm.pbf','kazakhstan.osm.pbf') {throw 'Invalid source'}
        $src=Join-Path $dir $row.file
        if (!(Test-Path -LiteralPath $src) -and $Download) {
            $tmp="$src.$([guid]::NewGuid().ToString('N')).partial"
            Invoke-WebRequest -Uri $row.url -OutFile $tmp
            if ((Get-FileHash $tmp).Hash -ne $row.sha256){throw "Wrong snapshot of $src"}
            [IO.File]::Move($tmp,$src)
        }
        if ((Get-Item $src).Length -ne $row.bytes -or (Get-FileHash $src).Hash -ne $row.sha256) {throw "Wrong source file $src"}
        $base=(New-Item -ItemType Directory -Force "$work/$($row.country)").FullName
        if ($row.country -eq 'kz') {
            $parts="$base/parts1560"
            if (!(Test-Path "$parts/report.tsv")) {
                & $bin split $src $parts --max-km 1560
                if ($LASTEXITCODE){throw 'Unable to split Kazakhstan'}
            }
            $report=@(Import-Csv "$parts/report.tsv" -Delimiter ([char]9))
            if ($report.Count -ne 3 -or $report.Where({$_.status -ne 'ready'}).Count -or
                (Test-Path "$parts/excluded-roads.tsv")) {throw 'Unexpected road coverage'}
            $maps=@(
                @{name='Казахстан запад'; id='osm-kazakhstan-zapad'; path="$parts/kazakhstan_n4796e05671.osm.pbf"}
                @{name='Казахстан юго-восток'; id='osm-kazakhstan-yugo-vostok'; path="$parts/kazakhstan_n4442e07633.osm.pbf"}
                @{name='Казахстан северо-восток'; id='osm-kazakhstan-severo-vostok'; path="$parts/kazakhstan_n5175e07692.osm.pbf"}
            )
        } else {
            $maps=@(@{name='Беларусь';id='osm-belarus';path=$src;center=@(53.9023,27.5618)})
        }
        $rows=foreach($map in $maps){
            $file=(Get-Item -LiteralPath $map.path).FullName
            $dest="$base/GPS_VEC/maps/$($map.id)"
            if (!(Test-Path -LiteralPath $dest)) {
                $job=@{name=$map.name;inputs=@($file);output="$base/GPS_VEC";center=$map.center;container=$false}
                $job | ConvertTo-Json | Set-Content "$base/$($map.id).json" -Encoding utf8NoBOM
                & $bin --config "$base/$($map.id).json" | Out-Host
                if ($LASTEXITCODE){throw "Failed to export $($map.name)"}
            }
            if ((Get-Content "$dest/name.txt" -Raw).Trim() -cne $map.name){throw "Unexpected map at $dest"}
            [pscustomobject]@{network=$map.id;file=$file}
        }
        $rows | Export-Csv "$base/manifest.tsv" -Delimiter ([char]9) -UseQuotes Never -Encoding utf8NoBOM
    }
} finally { Pop-Location }
