#requires -Version 7.2
# Build the user's local RLT1 file separately from the distributable M5 maps.
param(
    [string]$Source='data/schedules',
    [string]$Network='Russia/GPS_VEC/links/m5',
    [string]$Output='build/railclock/rebuilt',
    [string]$Snapshot='2026-12-27',
    [switch]$Refresh,
    [switch]$Install,
    [switch]$LocalZip
)
$ErrorActionPreference='Stop'
Push-Location (Split-Path -Parent $PSScriptRoot)
try {
    $stations='docs/benchmarks/moscow-rail-stations.tsv'
    dotnet build src/tools/schedules/ScheduleCheck.csproj -c Release --artifacts-path build/railclock/compiler --nologo
    if ($LASTEXITCODE) {throw 'Failed to build ScheduleCheck'}
    $compiler='build/railclock/compiler/bin/ScheduleCheck/release/ScheduleCheck.dll'
    if ($Refresh) {
        dotnet $compiler rail-refresh $Source $Network $stations $Output
    } else {
        dotnet $compiler rail $Source $Network $stations $Snapshot $Output
    }
    if ($LASTEXITCODE) {throw 'Failed to build RLT1'}
    $targets='Russia/GPS_VEC/links/m5','Vector/GPS_VEC/links/m5'
    if ($Install -or $LocalZip) {
        foreach ($name in 'map.bin','transit.bin','scheduled.bin','schedule.bin') {
            $hash=(Get-FileHash -LiteralPath "$Network/$name").Hash
            foreach ($target in $targets) {
                if ((Get-FileHash -LiteralPath "$target/$name").Hash -ne $hash) {throw "Different $target/$name"}
            }
        }
    }
    if ($Install) {
        foreach ($target in $targets) {
            foreach ($file in 'RAIL-SOURCES.txt','railtime.bin') {
                $destination=Join-Path (Resolve-Path $target) $file
                $temporary="$destination.$([guid]::NewGuid().ToString('N')).tmp"
                [IO.File]::Copy((Resolve-Path "$Output/$file").Path,$temporary)
                [IO.File]::Move($temporary,$destination,$true)
            }
        }
    }
    if ($LocalZip) {
        $files=[ordered]@{
            'UPDATE.txt'='docs/UPDATE-Rail-Local.txt'
            'GPS_VEC/EBOOT.PBP'='Vector/GPS_VEC/EBOOT.PBP'
            'GPS_VEC/languages/en.ini'='Vector/GPS_VEC/languages/en.ini'
        }
        foreach ($name in 'schedule.bin','scheduled.bin','SCHEDULE-SOURCES.txt') {
            $files["GPS_VEC/links/m5/$name"]="$Network/$name"
        }
        foreach ($name in 'railtime.bin','RAIL-SOURCES.txt') {
            $files["GPS_VEC/links/m5/$name"]="$Output/$name"
        }
        $path=Join-Path (Resolve-Path $Output) 'GPS-PSP-Vector-Rail-Local.zip'
        $tmp="$path.$([guid]::NewGuid().ToString('N')).tmp"
        $zip=[IO.Compression.ZipFile]::Open($tmp,'Create')
        try {
            foreach ($key in $files.Keys) {
                $null=[IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip,(Resolve-Path $files[$key]).Path,$key)
            }
        } finally {$zip.Dispose()}
        $zip=[IO.Compression.ZipFile]::OpenRead($tmp)
        try {
            foreach ($key in $files.Keys) {
                $stream=$zip.GetEntry($key).Open()
                try {
                    if ((Get-FileHash -InputStream $stream).Hash -ne (Get-FileHash $files[$key]).Hash) {throw "Mismatch $key"}
                } finally {$stream.Dispose()}
            }
        } finally {$zip.Dispose()}
        [IO.File]::Move($tmp,$path,$true)
        Write-Host "Verified $path"
    }
} finally {Pop-Location}
