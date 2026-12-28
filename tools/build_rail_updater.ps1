#requires -Version 7.2
# Portable private Windows build. Exclude all downloaded timetable pages.
param([string]$Network='Russia/GPS_VEC/links/m5',[string]$Output='build/railclock/updater')
$ErrorActionPreference='Stop'
Push-Location (Split-Path -Parent $PSScriptRoot)
try {
    $out=(New-Item -ItemType Directory -Force $Output).FullName
    $dir=(New-Item -ItemType Directory "$out/$([guid]::NewGuid().ToString('N'))").FullName
    dotnet publish src/tools/schedules/ScheduleCheck.csproj -c Release -r win-x64 --self-contained true -p:RailUpdater=true -p:PublishSingleFile=true -p:IncludeNativeLibrariesForSelfExtract=true -p:DebugType=None --artifacts-path build/railclock/updater-obj -o "$dir" --nologo
    if ($LASTEXITCODE) {throw 'Failed to build GPS-Rail-Update.exe'}
    New-Item -ItemType Directory "$dir/data/metro" -Force | Out-Null
    Copy-Item data/schedules/metro/stations.html,data/schedules/metro/snapshot.txt "$dir/data/metro"
    Copy-Item "$Network/transit.bin","$Network/scheduled.bin",docs/benchmarks/moscow-rail-stations.tsv,data/schedules/rail-cancellations.tsv "$dir/data"
    Copy-Item docs/UPDATE-Rail-PC.txt "$dir/README.txt"
    $archive="$out/GPS-Rail-Update-Windows-x64.zip"
    $tmp="$dir.tmp"
    [IO.Compression.ZipFile]::CreateFromDirectory($dir,$tmp)
    $zip=[IO.Compression.ZipFile]::OpenRead($tmp)
    try {
        foreach ($name in 'GPS-Rail-Update.exe','README.txt','data/rail-cancellations.tsv','data/moscow-rail-stations.tsv','data/transit.bin','data/scheduled.bin','data/metro/stations.html','data/metro/snapshot.txt') {
            $stream=$zip.GetEntry($name).Open()
            try {
                if ((Get-FileHash -InputStream $stream).Hash -ne (Get-FileHash "$dir/$name").Hash) {throw "Mismatch $name"}
            } finally {$stream.Dispose()}
        }
    } finally {$zip.Dispose()}
    [IO.File]::Move($tmp,$archive,$true)
    Write-Host "Verified $archive"
} finally {Pop-Location}
