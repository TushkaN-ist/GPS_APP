#requires -Version 7.2
param(
    [ValidateSet('All','Nodes','Graph','Install')][string]$Stage='All',
    [string]$Game='Russia/GPS_VEC',
    [string]$Engine='Exporter/engine/map_export.exe',
    [string]$Work='build/borders',
    [string]$Output='build/borders/out',
    [ValidateRange(1,6)][int]$Jobs=4,
    [string]$Ferries='data/ferries.tsv',
    [switch]$Winter,
    [switch]$RoadOnly,
    [switch]$Reuse
)
$ErrorActionPreference='Stop'
Push-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
try {
    $root=(Get-Location).Path
    if ($Stage -ne 'Install') { $exe=(Get-Item -LiteralPath $Engine).FullName }
    $game=(Get-Item -LiteralPath $Game).FullName
    $work=[IO.Path]::GetFullPath($Work,$root)
    $out=[IO.Path]::GetFullPath($Output,$root)
    if ($Winter) { $out=Join-Path $out 'winter' }
    $manifest=Join-Path $work 'manifest.tsv'
    $cache=Join-Path $work 'cache'
    $pairs=Join-Path $work 'pairs.bin'
    $candidates=Join-Path $work 'candidates.tsv'
    if ($Stage -eq 'Install') {
        if (!(Test-Path -LiteralPath "$game/EBOOT.PBP" -PathType Leaf)) { throw "No navigator at $game" }
        $dest=[IO.Directory]::CreateDirectory((Join-Path $game 'links')).FullName
        if ($Winter) { $dest=[IO.Directory]::CreateDirectory((Join-Path $dest 'winter')).FullName }
        # Each profile is self-contained. Check the header, then replace
        # only that profile after its staged copy has been verified.
        $files=foreach ($mode in 1,2,4) {
            $file=Get-Item -LiteralPath "$out/borders$mode.bin"
            $reader=[IO.BinaryReader]::new($file.OpenRead())
            try {
                if ([Text.Encoding]::ASCII.GetString($reader.ReadBytes(4)) -notin ('BDR1','BDR2') -or
                    $reader.ReadUInt32() -ne $mode -or $reader.ReadUInt32() -notin (1..128) -or
                    $reader.ReadUInt32() -notin (1..16384) -or $reader.ReadUInt32() -ne $file.Length) {
                    throw "Bad border header in $file"
                }
                $reader.BaseStream.Position=24+92
                if ($reader.ReadUInt32() -ne [int]$Winter.IsPresent) {throw "Wrong season in $file"}
            } finally { $reader.Dispose() }
            $file
        }
        if (!$Winter){ $files+=Get-Item -LiteralPath 'docs/BORDERS-LICENSE.txt' }
        foreach ($file in $files) {
            $target=Join-Path $dest $file.Name
            $hash=(Get-FileHash -LiteralPath $file.FullName).Hash
            if ((Test-Path -LiteralPath $target) -and (Get-FileHash -LiteralPath $target).Hash -eq $hash) { continue }
            $temp="$target.$([guid]::NewGuid().ToString('N')).tmp"
            [IO.File]::Copy($file.FullName,$temp)
            if ((Get-FileHash -LiteralPath $temp).Hash -ne $hash) {throw "Copy failed for $file"}
            [IO.File]::Move($temp,$target,$true)
        }
        Write-Host "Installed border profiles in $dest"
        return
    }
    if ($Stage -ne 'Graph') {
        & "$PSScriptRoot/border_sources.ps1" -Game $game -Output $manifest -Engine $exe
        $rows=@(Import-Csv -LiteralPath $manifest -Delimiter "`t" -Encoding utf8)
        $queue=foreach ($i in 0..($rows.Count-1)) {
            $row=$rows[$i]
            $pbf=Get-Item -LiteralPath $row.file
            $folder=Join-Path $cache ('{0:D3}-{1}' -f $i,$row.network)
            if ($Reuse -and (Test-Path -LiteralPath "$folder/done")) {
                $expected="$($pbf.FullName)`t$($pbf.Length)`t$($pbf.LastWriteTimeUtc.Ticks)"
                if ([IO.File]::ReadAllText("$folder/done") -ceq $expected) { continue }
            }
            [pscustomobject]@{id=$i;size=$pbf.Length;name=$pbf.Name}
        }
        # A separate worker per input releases its OSM node dictionary as soon
        # as that file is complete. Interleave large and small extracts.
        $sorted=@($queue | Sort-Object size -Descending)
        $jobsToRun=for ($left=0; $left -lt $sorted.Count/2; $left++) {
            $sorted[$left]
            $right=$sorted.Count-1-$left
            if ($right -ne $left) { $sorted[$right] }
        }
        $failed=@($jobsToRun | ForEach-Object -Parallel {
            if ($null -eq $_) { return }
            $item=$_
            $message=& $using:exe border_nodes scan $using:manifest $using:cache $item.id
            if ($LASTEXITCODE) { "$($item.name) $message" }
            else { Write-Host $message }
        } -ThrottleLimit $Jobs)
        if ($failed.Count) { throw "Border scan failed for $($failed -join ', ')" }
        & $exe border_nodes join $manifest $cache $pairs
        if ($LASTEXITCODE) { throw 'Joining shared OSM nodes failed' }
        & $exe border_nodes pick $manifest $pairs $candidates > "$work/summary.tsv"
        if ($LASTEXITCODE) { throw "Selecting border nodes failed. See $work/summary.tsv" }
        Write-Host (Get-Content -LiteralPath "$work/summary.tsv" -Tail 1)
    }
    if ($Stage -ne 'Nodes') {
        if (!(Test-Path -LiteralPath $candidates -PathType Leaf)) { throw "No candidates in $work" }
        [IO.Directory]::CreateDirectory($out) | Out-Null
        $options=@()
        if ($Winter){ $options+='--winter' }
        if (!$RoadOnly){ $options+=@('--ferries',$manifest,$Ferries) }
        & $exe border_graph $game $candidates $out @options
        if ($LASTEXITCODE) { throw 'Border graph export failed' }
    }
} finally {
    Pop-Location
}
