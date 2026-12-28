#requires -Version 7.2
# Offline checks. Source files are generated in build/ and contain no operator data.
$ErrorActionPreference = 'Stop'
Push-Location (Split-Path -Parent $PSScriptRoot)
try {
    dotnet build src/tools/schedules/ScheduleCheck.csproj -c Release --artifacts-path build/schedules/dotnet --nologo
    if ($LASTEXITCODE) {throw 'ScheduleCheck build failed'}
    $app = (Resolve-Path build/schedules/dotnet/bin/ScheduleCheck/release/ScheduleCheck.dll).Path
    $work = [IO.Directory]::CreateDirectory((Join-Path $PWD "build/schedules/tests/$([guid]::NewGuid().ToString('N'))"))
    function Test-Probe([int]$code, [string[]]$expected, [string[]]$probe) {
        $output = (& dotnet $app @probe 2>&1 | Out-String)
        if ($LASTEXITCODE -ne $code) {throw "Exit $LASTEXITCODE, expected $code. $output"}
        foreach ($s in $expected) {
            if (!$output.Contains($s)) {throw "Missing $s in $output"}
        }
    }

    $tgl = Join-Path $work 'terminal.json'
    '{"title":"Test","date":"01.01.2025","groups":[{"label":"Будни","columns":[{"stop":"А","times":["6:01","7:20","","6:30"]},{"stop":"Б","times":["6:03"]}]}]}' | Set-Content -LiteralPath $tgl
    Test-Probe 0 'ожидание 120 с' @('tgl',$tgl,'Будни','А','06:28')
    Test-Probe 2 'Нет отправления' @('tgl',$tgl,'Будни','А','07:21')

    $files = @{
        agency = @('agency_timezone','Europe/Moscow')
        routes = @('route_id,route_short_name,','r1,"A,1",','r2,B,')
        stops = @('stop_id,stop_name','s,"Парк ""Новый"""','t,Выход','u,Вход','v,Школа')
        calendar = @('service_id,monday,tuesday,wednesday,thursday,friday,saturday,sunday,start_date,end_date',
            'weekday,1,1,1,1,1,0,0,20250101,20251231')
        calendar_dates = @('service_id,date,exception_type','weekday,20250527,2','special,20250526,1')
        frequencies = @('trip_id,start_time,end_time,headway_secs,exact_times','headway,23:00:00,25:00:00,600,0')
        trips = @('route_id,trip_id,service_id','r1,one,weekday','r1,headway,weekday','r1,express,weekday',
            'r2,early,special','r2,next,special','r2,forbidden,special','r2,wrong,special')
        stop_times = @('trip_id,arrival_time,departure_time,stop_id,stop_sequence,pickup_type,drop_off_type',
            'one,23:50:00,23:50:00,s,1,,','one,24:20:00,24:20:00,t,2,,',
            'headway,23:49:00,23:49:00,s,1,,','headway,23:55:00,23:55:00,t,2,,',
            'express,24:10:00,24:10:00,t,20,,','express,23:54:00,23:55:00,s,10,,',
            'early,24:11:00,24:11:00,u,1,,','early,24:28:00,24:28:00,v,2,,',
            'next,24:14:00,24:15:00,u,1,,','next,24:30:00,24:30:00,v,2,,',
            'forbidden,24:12:00,24:12:00,u,1,1,','forbidden,24:18:00,24:18:00,v,2,,',
            'wrong,24:12:00,24:12:00,u,2,,','wrong,24:20:00,24:20:00,v,1,,')
    }
    function New-ProbeFeed([string]$name) {
        $path = Join-Path $work "$name.zip"
        $z = [IO.Compression.ZipFile]::Open($path, 'Create')
        try {
            foreach ($key in $files.Keys) {
                $w = [IO.StreamWriter]::new($z.CreateEntry("$key.txt").Open())
                try {foreach ($line in $files[$key]) {$w.WriteLine($line)}} finally {$w.Dispose()}
            }
        } finally {$z.Dispose()}
        return $path
    }
    $zip = New-ProbeFeed 'valid'
    Test-Probe 0 @('A,1 | Парк "Новый"', 'express | переход 0 с | ожидание 600 с',
        'next | переход 61 с | ожидание 239 с','2025-05-27 00:30:00') @(
        'gtfs',$zip,'2025-05-26','23:45','r1','s','t',0,'r2','u','v',61)
    Test-Probe 0 'early | переход 60 с | ожидание 0 с' @('gtfs',$zip,'2025-05-27','00:10','r2','u','v',60)
    Test-Probe 2 'scheduled_trips_today=0' @('gtfs',$zip,'2025-05-27','20:00','r1','s','t',0)
    Test-Probe 2 'нет подходящего рейса' @('gtfs',$zip,'2026-03-04','23:45','r1','s','t',0)
    $files.stop_times += 'express,23:10:00,23:11:00,u,15,,'
    $broken = New-ProbeFeed 'backward'
    Test-Probe 0 'one | переход 0 с' @('gtfs',$broken,'2025-05-26','23:45','r1','s','t',0)
    $files.calendar[1] = 'weekday,1,1,1,1,1,0,0,20260101,20251231'
    $invalid = New-ProbeFeed 'invalid'
    Test-Probe 1 'invalid_calendars=1' @('gtfs',$invalid,'2025-05-26','12:00')
    # Each Moscow dataset has its own ZIP and two header rows. Unmatched IDs must not inflate coverage.
    $tables = @{
        60661 = @('"Trip code";"Stop code";"Number stop";"Arrival time";"Departure time";"Type landing";"Type of trip";"Interval on the route";',
            '"x";"s";"1";"09:55:00";"10:00:00";"";"";"";', '"x";"t";"2";"10:15:00";"10:16:00";"";"";"";',
            '"absent";"t";"1";"10:15:00";"10:16:00";"";"";"";', '"absent";"absent";"3";"10:22:00";"10:23:00";"";"";"";')
        60662 = @('Stop code;Stop name;', 's;Парк;', 't;Институт;')
        60663 = @('Time zone;','Europe/Moscow;')
        60664 = @('Route code;Number of the route;', 'a;4;')
        60665 = @('Route code;Trip code;Code list of dates;Type of trip;', 'a;x;w;;')
        60666 = @('Code list of dates;Monday;Tuesday;Wednesday;Thursday;Friday;Saturday;Sunday;Start date of trip;End date of trip;',
            'w;1;1;1;1;1;0;0;20260101;20261231;')
    }
    foreach ($key in $tables.Keys) {
        $z = [IO.Compression.ZipFile]::Open((Join-Path $work "${key}CSV.zip"),'Create')
        try {
            $w = [IO.StreamWriter]::new($z.CreateEntry("data-$key.csv").Open())
            try {
                $w.WriteLine($tables[$key][0])
                $w.WriteLine('Подписи')
                foreach ($line in $tables[$key][1..($tables[$key].Count-1)]) {$w.WriteLine($line)}
            } finally {$w.Dispose()}
        } finally {$z.Dispose()}
    }
    Test-Probe 0 'stop_times=4 joined_calls=2 joined_trips=1' @('moscow',$work,'2026-12-28','09:50')
    Test-Probe 0 @('ожидание 600 с','2026-12-28 10:15:00') @('moscow',$work,'2026-12-28','09:50','a','s','t',0)
    Write-Host 'ScheduleCheck OK. Ten offline checks passed.'
} finally {Pop-Location}
