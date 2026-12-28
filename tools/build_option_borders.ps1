#requires -Version 7.2
# Run after build_borders.ps1 -Stage Nodes and the OPT road export.
# Each worker holds one regional graph in memory. All 42 outputs can be
# built independently, with each profile written atomically by the exporter.
param(
    [string]$Game='Russia/GPS_VEC',
    [string]$Engine='Exporter/engine/map_export.exe',
    [string]$Output='build/borders/out',
    [string]$Work='build/borders',
    [string]$Candidates,
    [string]$Manifest,
    [string]$Ferries='data/ferries.tsv',
    [Alias('ThrottleLimit')][ValidateRange(1,12)][int]$Jobs=3,
    [ValidateSet('All','Summer','Winter')][string]$Season='All',
    [ValidateSet(1,2,4)][int[]]$Modes=@(1,2,4),
    [ValidateRange(1,7)][int[]]$Options=1..7,
    [switch]$RoadOnly
)
$ErrorActionPreference='Stop'
Push-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
try {
    $exe=(Get-Item -LiteralPath $Engine).FullName
    $game=(Get-Item -LiteralPath $Game).FullName
    $root=(Get-Location).Path
    $out=[IO.Path]::GetFullPath($Output,$root)
    if (!$Candidates) { $Candidates=Join-Path $Work 'candidates.tsv' }
    $source=(Get-Item -LiteralPath $Candidates).FullName
    $water=@()
    if (!$RoadOnly) {
        if (!$Manifest) { $Manifest=Join-Path $Work 'manifest.tsv' }
        $water=@('--ferries',(Get-Item -LiteralPath $Manifest).FullName,(Get-Item -LiteralPath $Ferries).FullName)
    }
    $queue=@(foreach ($flags in $Options | Select-Object -Unique) {
        foreach ($mode in $Modes | Select-Object -Unique) {
            foreach ($seasonName in 'Summer','Winter') {
                if ($Season -notin 'All',$seasonName) { continue }
                $winter=$seasonName -eq 'Winter'
                $base=if ($winter) {Join-Path $out 'winter'} else {$out}
                [pscustomobject]@{
                    Mode=$mode
                    Flags=$flags
                    Winter=$winter
                    Directory=(Join-Path $base "opt$flags")
                }
            }
        }
    })
    if (!$queue.Count) {throw 'Expected at least one mode and one option set'}
    Write-Host "Building $($queue.Count) border graphs using $Jobs workers"
    # One process reads the PBF ferry sources once, then builds independent
    # matrices with at most Jobs concurrent workers.
    & $exe border_graph $game $source $out @water --batch $Jobs $Season ($Modes -join ',') ($Options -join ',')
    if ($LASTEXITCODE) {throw "Border graph export returned $LASTEXITCODE"}
    foreach ($item in $queue) {
        $file=Join-Path $item.Directory "borders$($item.Mode).bin"
        $bin=Get-Item -LiteralPath $file
        $reader=[IO.BinaryReader]::new($bin.OpenRead())
        try {
            $magic=[Text.Encoding]::ASCII.GetString($reader.ReadBytes(4))
            $mode=$reader.ReadUInt32()
            $networks=$reader.ReadUInt32()
            if ($magic -notin 'BDR1','BDR2' -or $mode -ne $item.Mode -or
                $networks -notin (1..128) -or $reader.ReadUInt32() -notin (1..16384) -or
                $reader.ReadUInt32() -ne $bin.Length) {throw "Invalid BDR header in $file"}
            $variant=2*$item.Flags+[int]$item.Winter
            for ($i=0; $i -lt $networks; ++$i) {
                $reader.BaseStream.Position=24+96*$i+92
                if ($reader.ReadUInt32() -ne $variant) {throw "Wrong options or season in network $i in $file"}
            }
        } finally { $reader.Dispose() }
    }
    Write-Host "Verified headers of $($queue.Count) border graphs."
} finally {
    Pop-Location
}
