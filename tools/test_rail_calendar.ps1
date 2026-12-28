#requires -Version 7.2
# Offline verification of the private Moscow reference snapshot. Read the
# accessible text for each service date independently of the importer's CSS.
param([string]$Source='data/schedules',[string]$Build='build/railclock/rebuilt')
$ErrorActionPreference='Stop'
Push-Location (Split-Path -Parent $PSScriptRoot)
try {
    $bin=[IO.File]::ReadAllBytes((Resolve-Path "$Build/railtime.bin"))
    function Read-RailWord([int]$index) {[BitConverter]::ToUInt32($bin,4*$index)}
    if ([Text.Encoding]::ASCII.GetString($bin,0,4) -cne 'RLT1' -or (Read-RailWord 1) -ne 2 -or
        (Read-RailWord 4) -ne 20261227 -or (Read-RailWord 5) -ne 20270125) {throw 'Expected RLT1 v2 for 27.12.2026'}
    $rows=Import-Csv "$Build/train-days.tsv" -Delimiter ([char]9)
    $start=[datetime]::new(2026,12,26)
    $offset=11+(Read-RailWord 6)+2*(Read-RailWord 7)
    if ($rows.Count -ne 3244 -or (Read-RailWord 8) -ne $rows.Count -or (Read-RailWord 9) -ne 77831) {throw 'Trip count'}
    $skip=@{}
    foreach ($row in Import-Csv "$Source/rail-cancellations.tsv" -Delimiter ([char]9)) {
        for ($d=$row.first; $d -le $row.last; $d=([datetime]::ParseExact($d,'yyyy-MM-dd',[cultureinfo]::InvariantCulture)).AddDays(1).ToString('yyyy-MM-dd')) {
            $skip["$($row.key)/$d"]=$true
        }
    }
    $special=$cancelled=0
    for ($i=0; $i -lt $rows.Count; $i++) {
        $row=$rows[$i]
        $path="$Source/calendars/$($row.key).html"
        $active=$null
        if (Test-Path -LiteralPath $path) {
            $special++
            $active=@{}
            foreach ($m in [regex]::Matches([IO.File]::ReadAllText((Resolve-Path -LiteralPath $path)),
                'aria-label="(\d\d\.\d\d\.\d{4}) — есть отправление')) { $active[$m.Groups[1].Value]=$true }
        }
        $expected=0
        for ($day=0; $day -le 30; $day++) {
            $date=$start.AddDays($day)
            if ($null -ne $active -and !$active[$date.ToString('dd.MM.yyyy')]) {continue}
            if ($skip["$($row.key)/$($date.ToString('yyyy-MM-dd'))"]) { $cancelled++; continue }
            $expected=$expected -bor (1 -shl $day)
        }
        $number=(Read-RailWord ($offset+$rows.Count+4*$i+2)) -band 65535
        if ($number -ne [int]$row.number -or (Read-RailWord ($offset+$i)) -ne $expected -or
            $expected.ToString('x8') -cne $row.days_hex) {throw "Mismatch $($row.key)"}
    }
    if ($special -ne 808 -or $cancelled -ne 66) {throw 'Missing service dates or cancellations'}
    Write-Host "Verified $($rows.Count*31) bits for $($rows.Count) trains, $special special calendars, $cancelled cancellations."
} finally {Pop-Location}
