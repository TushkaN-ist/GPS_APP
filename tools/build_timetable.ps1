#requires -Version 7.2
# Rebuild the archived Moscow schedule without replacing the original M5 graph.
param(
    [string]$Source = 'data/schedules/moscow-aug',
    [string]$Network = 'Russia/GPS_VEC/links/m5',
    [string]$Output = 'build/timetable/rebuilt',
    [switch]$Install
)
$ErrorActionPreference='Stop'
Push-Location (Split-Path -Parent $PSScriptRoot)
try {
    # The archive label in the UI is tied to this snapshot.
    $inputs = @('data/osm/moscow.osm.pbf','data/osm/moscow_oblast.osm.pbf')
    foreach ($path in $inputs + @("$Network/map.bin","$Network/transit.bin")) {
        if (!(Test-Path -LiteralPath $path -PathType Leaf)) {throw "Missing $path"}
    }
    foreach ($number in 60661..60666) {
        if (!(Test-Path -LiteralPath "$Source/${number}CSV.zip")) {throw "Missing ${number}CSV.zip"}
    }
    $targets = @('Russia/GPS_VEC/links/m5','Vector/GPS_VEC/links/m5')
    if ($Install) {
        foreach ($name in 'map.bin','transit.bin') {
            $hash=(Get-FileHash -LiteralPath "$Network/$name").Hash
            foreach ($target in $targets) {
                if ((Get-FileHash -LiteralPath "$target/$name").Hash -ne $hash) {throw "Different $target/$name"}
            }
        }
        foreach ($row in Get-Content -LiteralPath 'docs/benchmarks/moscow-aug.sha256') {
            if ($row -notmatch '^([0-9A-Fa-f]{64})  (6066[1-6]CSV\.zip)$' -or
                (Get-FileHash -LiteralPath "$Source/$($Matches[2])").Hash -ne $Matches[1]) {
                throw 'Expected the August timetable snapshot for this version of the app'
            }
        }
    }
    dotnet build src/tools/schedules/ScheduleCheck.csproj -c Release -p:WithOsm=true --artifacts-path build/timetable/compiler --nologo
    if ($LASTEXITCODE) {throw 'Failed to build ScheduleCheck'}
    dotnet build/timetable/compiler/bin/ScheduleCheck/release/ScheduleCheck.dll export $Source $Network $Output @inputs
    if ($LASTEXITCODE) {throw 'Failed to compile the timetable'}
    Copy-Item -LiteralPath docs/SCHEDULE-SOURCES.txt -Destination $Output
    if ($Install) {
        foreach ($target in $targets) {
            foreach ($file in 'scheduled.bin','SCHEDULE-SOURCES.txt','schedule.bin') {
                $destination = Join-Path (Resolve-Path $target) $file
                $temporary = "$destination.$([guid]::NewGuid().ToString('N')).tmp"
                try {
                    [IO.File]::Copy((Resolve-Path "$Output/$file").Path,$temporary)
                    [IO.File]::Move($temporary,$destination,$true)
                } finally {
                    if (Test-Path -LiteralPath $temporary) {Remove-Item -LiteralPath $temporary}
                }
            }
        }
    }
} finally {Pop-Location}
