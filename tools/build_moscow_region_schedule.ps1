#requires -Version 7.2
# Recompile Moscow's offline SCH1 and RLT1 for the standalone WLD1 export.
# Use -Package .../osm-moscow.gpsdata to place the timetable beside the
# matching .gpsmap or -Install for an unpacked test network.
# The station list is tied to the original M5 TRN1, never to the new numbering.
param(
    [string]$Network='build/road6/stage/GPS_VEC/maps/osm-moscow',
    [string]$Reference='Vector/GPS_VEC/links/m5',
    [ValidateNotNullOrEmpty()][string]$Package,
    [switch]$Install
)
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest

function Read-RailStations([string]$Folder) {
    $projection=[IO.File]::ReadAllBytes("$Folder/map.bin")
    if ($projection.Length -ne 112 -or [Text.Encoding]::ASCII.GetString($projection,0,4) -cne 'WLD1' -or
        [BitConverter]::ToInt32($projection,4) -ne 1 -or $projection[80]) {
        throw "Expected a self-contained WLD1 network in $Folder"
    }
    $lat=[BitConverter]::ToDouble($projection,8)
    $lon=[BitConverter]::ToDouble($projection,16)
    $scale=[BitConverter]::ToDouble($projection,24)
    $bytes=[IO.File]::ReadAllBytes("$Folder/transit.bin")
    $stations=[BitConverter]::ToInt32($bytes,8)
    $lines=[BitConverter]::ToInt32($bytes,12)
    $calls=[BitConverter]::ToInt32($bytes,16)
    $lineBase=24+12*$stations
    $callsBase=$lineBase+16*$lines
    $textBase=$bytes.Length-[BitConverter]::ToInt32($bytes,20)
    if ([Text.Encoding]::ASCII.GetString($bytes,0,4) -cne 'TRN1' -or [BitConverter]::ToInt32($bytes,4) -ne 1 -or
        $stations -lt 1 -or $stations -gt 65535 -or $lines -lt 1 -or $lines -gt 65535 -or $calls -lt 1 -or $calls -gt 1000000 -or
        $textBase -ne $callsBase+12*$calls -or $textBase -ge $bytes.Length) {throw "Invalid TRN1 in $Folder"}

    # Include train stops only, recording the OSM route relations that serve them.
    $result=@{}
    for ($i=0;$i -lt $lines;$i++) {
        $line=$lineBase+$i*16
        $kind=$bytes[$line+6]
        if ($kind -gt 2) {break}
        if ($kind -ne 2) {continue}
        $relation=[BitConverter]::ToUInt32($bytes,$line+12)
        $first=[BitConverter]::ToInt32($bytes,$line)
        $count=[BitConverter]::ToUInt16($bytes,$line+4)
        if ($first -lt 0 -or $first+$count -gt $calls) {throw 'Invalid TRN1 call range'}
        for ($c=$first;$c -lt $first+$count;$c++) {
            $id=[int][BitConverter]::ToUInt16($bytes,$callsBase+$c*12)
            if ($id -ge $stations) {throw 'Invalid TRN1 station id'}
            if (!$result.ContainsKey($id)) {
                $at=24+12*$id
                $x=[BitConverter]::ToInt32($bytes,$at)
                $y=[BitConverter]::ToInt32($bytes,$at+4)
                $index=$textBase+[BitConverter]::ToInt32($bytes,$at+8)
                $name=[Text.Encoding]::UTF8.GetString($bytes,$index,[Array]::IndexOf($bytes,[byte]0,$index)-$index)
                $result[$id]=[pscustomobject]@{
                    Id=$id; Name=$name; Lat=$lat-$y/111320; Lon=$lon+$x/$scale
                    Lines=[Collections.Generic.HashSet[uint32]]::new()
                }
            }
            $null=$result[$id].Lines.Add($relation)
        }
    }
    return $result
}

function Convert-RailStationIds([string]$Original,[string]$Region,[string]$Output) {
    # Refuse to use identifiers with a different source graph, even if some
    # stations have names in common (e.g. the two platforms in Bolshevo).
    if ((Get-FileHash -LiteralPath "$Original/transit.bin").Hash -ne
        '5B21139D8C2B31D3717739C0641DB8B9913611734A4294D6E9096163A516256E') {
        throw 'Use the M5 graph matching docs/benchmarks/moscow-rail-stations.tsv'
    }
    $old=Read-RailStations $Original
    $new=Read-RailStations $Region
    $byName=@{}
    foreach ($s in $new.Values) {$byName[$s.Name]+= @($s)}
    $used=[Collections.Generic.HashSet[int]]::new()
    $rows=Import-Csv -LiteralPath 'docs/benchmarks/moscow-rail-stations.tsv' -Delimiter ([char]9)
    $table=foreach ($row in $rows) {
        $source=$old[[int]$row.station]
        if (!$source -or $source.Name -cne $row.name) {throw "Stale M5 record for $($row.slug)"}
        # Only rounding error in the two metre grids is permitted. Never use
        # nearest name alone or silently skip a station on an active route.
        $matchesFound=@($byName[$source.Name] | Where-Object {
            $_ -and $_.Name -ceq $source.Name -and
            [math]::Abs(($_.Lat-$source.Lat)*111320) -le 3 -and
            [math]::Abs(($_.Lon-$source.Lon)*63000) -le 3 -and
            $source.Lines.Overlaps($_.Lines)
        })
        if ($matchesFound.Count -ne 1 -or !$used.Add($matchesFound[0].Id)) {
            throw "Missing or ambiguous station $($row.slug), old TRN1 id $($row.station)"
        }
        $row.slug,$matchesFound[0].Id,$source.Name -join [char]9
    }
    if ($used.Count -ne 580) {throw 'Incomplete archived station list'}
    @('slug','station','name' -join [char]9) + $table | Set-Content -LiteralPath $Output -Encoding utf8NoBOM
    Write-Host "Matched $($used.Count) station boards to the regional TRN1"
}

Push-Location (Split-Path -Parent $PSScriptRoot)
try {
    $folder=(Get-Item -LiteralPath $Network).FullName
    $m5=(Get-Item -LiteralPath $Reference).FullName
    if ($Package) {
        if ($Install) {throw 'Choose either -Install or -Package'}
        if ([IO.Path]::GetExtension($Package) -ine '.gpsdata') {throw 'Expected a .gpsdata destination'}
        $Package=[IO.Path]::GetFullPath($Package,(Get-Location).Path)
        if (Test-Path -LiteralPath $Package) {throw "Package already exists: $Package"}
    }
    if ($Install -and !$folder.StartsWith((Get-Item 'build').FullName+'\',[StringComparison]::OrdinalIgnoreCase)) {
        throw 'Install only into a standalone export staged under build/'
    }
    $root=(New-Item -ItemType Directory -Force 'build/road6/schedule').FullName
    $work=(New-Item -ItemType Directory "$root/$([guid]::NewGuid().ToString('N'))").FullName
    Write-Host "Schedule reports in $work"
    $source='data/schedules'
    $pbf='data/osm/moscow.osm.pbf','data/osm/moscow_oblast.osm.pbf'
    foreach ($line in Get-Content -LiteralPath 'docs/benchmarks/moscow-aug.sha256') {
        if ($line -notmatch '^([0-9A-Fa-f]{64})  (6066[1-6]CSV\.zip)$' -or
            (Get-FileHash -LiteralPath "$source/moscow-aug/$($Matches[2])").Hash -ne $Matches[1]) {
            throw 'The archived Moscow surface timetable does not match the application snapshot'
        }
    }
    $stamp=(Get-Content -LiteralPath "$source/metro/snapshot.txt" -Raw).Trim()
    if ($stamp -ne '2026-12-27') {throw 'Expected the original December metro and rail snapshot'}
    Copy-Item -LiteralPath "$folder/map.bin","$folder/transit.bin" -Destination $work
    Convert-RailStationIds $m5 $work "$work/stations.tsv"
    dotnet build src/tools/schedules/ScheduleCheck.csproj -c Release -p:WithOsm=true --artifacts-path "$root/compiler" --nologo
    if ($LASTEXITCODE) {throw 'Failed to build ScheduleCheck'}
    $compiler="$root/compiler/bin/ScheduleCheck/release/ScheduleCheck.dll"
    dotnet $compiler export "$source/moscow-aug" $work $work @pbf
    if ($LASTEXITCODE) {throw 'Failed to compile the regional SCH1'}
    # The rail command also emits an update archive with old M5 install paths.
    # Only use the two verified standalone files, never ship the generated ZIP.
    dotnet $compiler rail $source $work "$work/stations.tsv" $stamp "$work/rail" |
        Where-Object {$_ -notlike '*GPS-PSP-Rail-Dates.zip'}
    if ($LASTEXITCODE) {throw 'Failed to compile the regional RLT1'}
    Remove-Item -LiteralPath "$work/rail/GPS-PSP-Rail-Dates.zip"
    Copy-Item -LiteralPath 'docs/SCHEDULE-SOURCES.txt',"$work/rail/RAIL-SOURCES.txt","$work/rail/railtime.bin" -Destination $work
    foreach ($name in 'map.bin','transit.bin') {
        if ((Get-FileHash -LiteralPath "$folder/$name").Hash -ne (Get-FileHash -LiteralPath "$work/$name").Hash) {
            throw "Export changed during compilation: $name"
        }
    }
    if ($Package) {
        $tool=& "$PSScriptRoot/build_maps.ps1"
        & $tool pack $work $Package
        if ($LASTEXITCODE) {throw "Failed to pack $Package"}
        & $tool verify $Package
        if ($LASTEXITCODE) {throw "Failed to verify $Package"}
    } elseif ($Install) {
        $files='scheduled.bin','schedule.bin','railtime.bin','SCHEDULE-SOURCES.txt','RAIL-SOURCES.txt'
        foreach ($name in $files) {
            $path=Join-Path $folder $name
            $temp="$path.$([guid]::NewGuid().ToString('N')).tmp"
            try {
                [IO.File]::Copy("$work/$name",$temp)
                if ((Get-FileHash $temp).Hash -ne (Get-FileHash "$work/$name").Hash) {throw "Copy failed for $name"}
                [IO.File]::Move($temp,$path,$true)
            } finally {
                if (Test-Path -LiteralPath $temp) {Remove-Item -LiteralPath $temp}
            }
        }
        Write-Host "Installed regional schedules in $folder"
    }
} finally {Pop-Location}
