#requires -Version 7.2
param(
    [ValidateSet('Download','Maps','M5','All')][string]$Stage='Maps',
    [string[]]$Regions,
    [ValidateRange(1,8)][int]$Jobs=2,
    [string]$Output='Russia',
    [string]$Engine='Exporter/engine/map_export.exe'
)
$ErrorActionPreference='Stop'
$oldOmp=$env:OMP_NUM_THREADS
Push-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
try {
    . "$PSScriptRoot/russia.ps1"
    $root=(Get-Location).Path
    $game=Join-Path ([IO.Path]::GetFullPath($Output,$root)) 'GPS_VEC'
    $engine=[IO.Path]::GetFullPath($Engine,$root)
    $work=Join-Path $root 'build/russia'
    $sources=@(Get-RussiaSources)
    if ($Regions) {
        $Regions=$Regions -split ','
        foreach ($code in $Regions) {
            if ($code -notin $sources.slug) { throw "Unknown region $code" }
        }
        $sources=@($sources | Where-Object slug -in $Regions)
    }

    if ($Stage -in 'All','Download') {
        # Keep local snapshots, including the exact sources used for M5.
        New-Item -ItemType Directory -Force data/osm/russia | Out-Null
        foreach ($source in $sources) {
            $dest=$source.file
            if (Test-Path -LiteralPath $dest -PathType Leaf) { continue }
            Write-Host "Download $($source.slug)"
            $options='-fsSL','--retry','3','--connect-timeout','20','--speed-time','60','--speed-limit','2048'
            $md5=curl.exe @options "$($source.url).md5"
            if ($LASTEXITCODE -or $md5 -notmatch '^([a-fA-F0-9]{32})\s') {throw "No checksum for $dest"}
            $expected=$Matches[1]
            curl.exe @options -o "$dest.partial" $source.url
            if ($LASTEXITCODE -or (Get-FileHash -LiteralPath "$dest.partial" -Algorithm MD5).Hash -ne $expected) {
                throw "Download or checksum error for $dest"
            }
            [IO.File]::Move("$dest.partial",$dest)
        }
        if ($Stage -eq 'Download') { return }
    }

    if (!(Test-Path -LiteralPath $game)) {
        New-Item -ItemType Directory -Force (Split-Path -Parent $game) | Out-Null
        Copy-Item -LiteralPath 'Exporter/template/GPS_VEC' -Destination $game -Recurse
    }
    if (!(Test-Path -LiteralPath "$game/EBOOT.PBP" -PathType Leaf)) { throw "No EBOOT in $game" }
    New-Item -ItemType Directory -Force "$game/maps" | Out-Null
    if ($Stage -in 'All','M5') {
        # Only the public map files. Never copy voices, device state or user preferences.
        foreach ($relative in Get-RussiaM5Files) {
            $from=Join-Path $root "Vector/GPS_VEC/$relative"
            $to=Join-Path $game $relative
            New-Item -ItemType Directory -Force (Split-Path -Parent $to) | Out-Null
            $expected=(Get-FileHash -LiteralPath $from).Hash
            if (!(Test-Path -LiteralPath $to)) { [IO.File]::Copy($from,$to) }
            if ((Get-FileHash -LiteralPath $to).Hash -ne $expected) { throw "Conflicting M5 file $to" }
        }
        Write-Host 'M5 verified'
        if ($Stage -eq 'M5') { return }
    }

    $env:OMP_NUM_THREADS='2'
    New-Item -ItemType Directory -Force "$work/jobs","$work/logs" | Out-Null
    $installed=Get-RussiaInstalled $game
    $queue=foreach ($source in $sources) {
        if ($source.m5) { continue }
        $titles=$source.titles
        if (!@($titles | Where-Object { !$installed.ContainsKey($_) }).Count) { continue }
        if (!(Test-Path -LiteralPath $source.file -PathType Leaf)) { throw "Missing $($source.file). Run -Stage Download." }
        $files=@($source.file)
        if ($titles.Count -gt 1) {
            $dest=Join-Path $work "parts/$($source.slug)/$((Get-FileHash -LiteralPath $source.file).Hash)"
            if (!(Test-Path -LiteralPath "$dest/report.tsv")) {
                & $engine split $source.file $dest *> "$work/logs/$($source.slug)-split.log"
                if ($LASTEXITCODE) {throw "Split failed for $($source.slug), see $work/logs"}
            }
            $rows=@(Import-Csv -LiteralPath "$dest/report.tsv" -Delimiter ([char]9))
            if ($rows.Count -ne $titles.Count -or @($rows|Where-Object status -ne 'ready').Count) {
                throw "Check new coverage and part names in data/russia.csv against $dest/report.tsv"
            }
            $files=@(foreach ($row in $rows) { Join-Path $dest $row.file })
        }
        for ($i=0; $i -lt $files.Count; $i++) {
            if (!$installed.ContainsKey($titles[$i])) {
                [pscustomobject]@{code="$($source.slug)-$i";title=$titles[$i];file=$files[$i]}
            }
        }
    }
    $failed=@($queue | ForEach-Object -Parallel {
        $ErrorActionPreference='Stop'
        $item=$_
        $job=Join-Path $using:work "jobs/$($item.code).json"
        $log=Join-Path $using:work "logs/$($item.code).log"
        Write-Host "Export $($item.title)"
        @{name=$item.title;inputs=@($item.file);output=$using:game;container=$false}|ConvertTo-Json|Set-Content -Encoding utf8 -LiteralPath $job
        & $using:engine --config $job *> $log
        if ($LASTEXITCODE) { "$($item.title) ($log)" }
    } -ThrottleLimit $Jobs)
    if ($failed.Count) {throw "Export failed for $($failed -join ', ')"}
    $installed=Get-RussiaInstalled $game
    foreach ($source in $sources) {
        if (!$source.m5) {
            foreach ($title in $source.titles) { if (!$installed.ContainsKey($title)) { throw "Missing $title" } }
        }
    }
    Write-Host "$($installed.Count) maps installed"
} finally {
    $env:OMP_NUM_THREADS=$oldOmp
    Pop-Location
}
