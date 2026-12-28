#requires -Version 7.2
# SCH1 writer tests use small artificial feeds, without downloading a map or opening installed files.
$ErrorActionPreference='Stop'
Push-Location (Split-Path -Parent $PSScriptRoot)
try {
    dotnet build src/tools/schedules/ScheduleCheck.csproj -c Release --artifacts-path build/timetable/export/check-obj --nologo
    if ($LASTEXITCODE) {throw 'ScheduleCheck build failed'}
    $app=(Resolve-Path build/timetable/export/check-obj/bin/ScheduleCheck/release/ScheduleCheck.dll).Path
    $work=[IO.Directory]::CreateDirectory((Join-Path $PWD "build/timetable/export/checks/$([guid]::NewGuid().ToString('N'))")).FullName

    function New-MoscowTable([int]$number,[string[]]$rows) {
        $path=Join-Path $work "$($number)CSV.zip"
        $f=[IO.File]::Open($path,[IO.FileMode]::Create)
        $zip=[IO.Compression.ZipArchive]::new($f,'Create')
        try {
            $writer=[IO.StreamWriter]::new($zip.CreateEntry("data-$number.csv").Open())
            try {
                $writer.WriteLine($rows[0])
                $writer.WriteLine('Заголовки')
                foreach($r in $rows[1..($rows.Length-1)]) {$writer.WriteLine($r)}
            } finally {$writer.Dispose()}
        } finally {$zip.Dispose()}
    }

    $w=[IO.BinaryWriter]::new([IO.File]::Create("$work/map.bin"))
    try {
        $w.Write([Text.Encoding]::ASCII.GetBytes('WLD1'))
        $w.Write(1);$w.Write(55.75);$w.Write(37.6);$w.Write(62500.0);$w.Write([byte[]]::new(80))
    } finally {$w.Dispose()}
    # Two equal bus numbers, one local and one outside the scheduled area.
    $w=[IO.BinaryWriter]::new([IO.File]::Create("$work/transit.bin"))
    try {
        $w.Write([Text.Encoding]::ASCII.GetBytes('TRN1'))
        foreach($n in 1,4,2,4,5) {$w.Write($n)}
        foreach($x in 0,500,7000,7500) {$w.Write($x);$w.Write(0);$w.Write(0)}
        foreach($i in 0,1) {
            $w.Write([int]($i*2));$w.Write([uint16]2);$w.Write([byte]3);$w.Write([byte]0);$w.Write(2);$w.Write([int](72+$i))
        }
        foreach($i in 0..3) {
            $w.Write([uint16]$i);$w.Write([uint16]3)
            if ($i%2 -eq 0) {$w.Write(500);$w.Write(100)} else {$w.Write(0);$w.Write(0)}
        }
        $w.Write([byte[]](65,0,49,50,0))
    } finally {$w.Dispose()}

    New-MoscowTable 60662 @('Stop code;Stop name;Centroid;', '10;A;{coordinates=[37.6,55.75]};',
        '11;B;{coordinates=[37.608,55.75]};','12;C;{coordinates=[37.616,55.75]};',
        '13;D;{coordinates=[37.632,55.75]};')
    New-MoscowTable 60663 @('Agency code;Time zone;','1;Europe/Moscow;')
    New-MoscowTable 60664 @('Route code;Agency code;Number of the route;Type of route;',
        '141500123;1;12;3;','141500124;1;13;0;','141500125;1;Т;5;')
    $calendar='Code list of dates;Monday;Tuesday;Wednesday;Thursday;Friday;Saturday;Sunday;Start date of trip;End date of trip;'
    New-MoscowTable 60666 @($calendar,'x;1;0;0;0;0;0;1;20260101;20261231;')
    $runs=[ordered]@{
        night=@(141500123,10,'25:00',11,'25:02');day=@(141500123,10,'08:00',11,'08:02')
        tram=@(141500124,11,'08:05',12,'08:06');trolley=@(141500125,12,'08:07',13,'08:09')
        wrong=@(141500123,10,'07:05',11,'07:04');jump=@(141500123,10,'08:00',13,'08:00')
        missing=@(141500123,10,'08:00',99,'08:02');combined=@(141500123,10,'08:00',12,'08:00',13,'08:00')
    }
    $trips=@('Route code;Code list of dates;Trip code;Type of trip;')
    $calls=@('Trip code;Arrival time;Departure time;Stop code;Type landing;Number stop;Type of trip;Interval on the route;')
    foreach ($pair in $runs.GetEnumerator()){
        $run=$pair.Value
        $trips+="$($run[0]);x;$($pair.Key);;"
        for ($j=$run.Length-2; $j -gt 0; $j-=2) {
            $clock=$run[$j+1]+':00'
            $calls+="$($pair.Key);$clock;$clock;$($run[$j]);;$j;;;"
        }
    }
    New-MoscowTable 60665 $trips
    New-MoscowTable 60661 $calls
    $result=(& dotnet $app export $work $work "$work/out" | Out-String)
    if ($LASTEXITCODE -or $result -notmatch 'exported_runs=4 too_fast=2' -or
        $result -notmatch 'replaced_osm_patterns=1 retained_osm_patterns=1') {throw $result}

    $sch=[IO.File]::ReadAllBytes("$work/out/schedule.bin")
    $trn=[IO.File]::ReadAllBytes("$work/out/scheduled.bin")
    function Read-Word($bytes,$offset) {[BitConverter]::ToUInt32($bytes,$offset)}
    function Read-Short($bytes,$offset) {[BitConverter]::ToUInt16($bytes,$offset)}
    if ([Text.Encoding]::ASCII.GetString($sch,0,4) -ne 'SCH1' -or
        (Read-Word $sch 16) -ne 4 -or (Read-Word $sch 20) -ne 1 -or
        (Read-Word $sch 24) -ne 1 -or (Read-Word $sch 28) -ne 4 -or
        (Read-Word $sch 32) -ne 6 -or (Read-Word $sch 48) -ne 65 -or
        (Read-Short $sch 60) -ne 2 -or (Read-Short $sch 62) -ne 1 -or
        (Read-Short $sch 88) -ne 480 -or (Read-Short $sch 94) -ne 1500 -or
        $sch[113] -ne 2 -or $sch.Length -ne 118) {throw 'Invalid SCH1 calendar, sorted runs or compressed profiles'}
    $lines=24+12*(Read-Word $trn 8)
    if ((Read-Word $trn 12) -ne 4 -or (Read-Word $trn ($lines+12)) -ne 73 -or
        (Read-Word $trn ($lines+28)) -ne 141500123 -or $trn[$lines+22] -ne 3 -or
        $trn[$lines+38] -ne 4 -or $trn[$lines+54] -ne 5) {throw 'Invalid TRN1 service replacement'}

    $before=Get-FileHash "$work/out/*.bin"
    New-MoscowTable 60666 @($calendar,'x;1;0;0;0;0;0;1;20261231;20260101;')
    $errorText=(& dotnet $app export $work $work "$work/out" 2>&1 | Out-String)
    if ($LASTEXITCODE -ne 1 -or $errorText -notmatch 'calendar' -or
        (Compare-Object $before (Get-FileHash "$work/out/*.bin") -Property Hash)) {throw 'Failed export affected previous files'}
    Write-Host 'SCH1 export OK. Calendars, mixed services, midnight, ordering, speed, missing stops and preservation verified.'
} finally {Pop-Location}
