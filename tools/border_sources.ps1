#requires -Version 7.2
param(
    [string]$Game = 'Russia/GPS_VEC',
    [string]$Output = 'build/borders/manifest.tsv',
    [string]$Engine = 'Exporter/engine/map_export.exe'
)
$ErrorActionPreference = 'Stop'
Push-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
try {
. "$PSScriptRoot/russia.ps1"
$installed = Get-RussiaInstalled $Game
$snapshot = @{}
$reference = 'docs/benchmarks/russia-sources-021.csv'
if (Test-Path -LiteralPath $reference) {
    foreach ($row in Import-Csv -LiteralPath $reference -Delimiter ';' -Encoding utf8) {
        $snapshot[$row.Id]=$row.SHA256
    }
}
$rows = foreach ($source in Get-RussiaSources) {
    $files = @($source.file)
    if ($source.titles.Count -gt 1) {
        $hash=(Get-FileHash -LiteralPath $source.file -Algorithm SHA256).Hash
        $folder="build/russia/parts/$($source.slug)/$hash"
        $old="build/russia-split/parts/$($source.slug)"
        if (!(Test-Path -LiteralPath "$folder/report.tsv")) {
            # The unversioned parts were generated only for the recorded 0.21 snapshot.
            if ($snapshot[$source.slug] -eq $hash -and (Test-Path -LiteralPath "$old/report.tsv")) {
                $folder=$old
            } else {
                & $Engine split $source.file $folder | Out-Host
                if ($LASTEXITCODE) {throw "Split failed for $($source.slug)"}
            }
        }
        $partsReport = @(Import-Csv -LiteralPath "$folder/report.tsv" -Delimiter "`t" -Encoding utf8)
        if ($partsReport.Count -ne $source.titles.Count -or $partsReport.Where({$_.status -ne 'ready'}).Count) {
            throw "Incomplete split: $folder"
        }
        $files = @($partsReport | ForEach-Object {
            if ($_.file -notmatch '^[a-z0-9_]+\.osm\.pbf$') { throw "Invalid part name in $folder" }
            Join-Path $folder $_.file
        })
    }
    for ($i=0; $i -lt $files.Count; ++$i) {
        $title = $source.titles[$i]
        if ($source.m5) { $network = 'm5' }
        elseif ($installed.ContainsKey($title)) { $network = $installed[$title].Name }
        else { throw "No installed map for $title" }
        $file = (Get-Item -LiteralPath $files[$i]).FullName
        "$network`t$file"
    }
}
$target = [IO.Path]::GetFullPath($Output, (Get-Location).Path)
[IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($target)) | Out-Null
@("network`tfile") + $rows | Set-Content -LiteralPath $target -Encoding utf8
Write-Host "$($rows.Count) PBF files in $target"
} finally {
    Pop-Location
}
