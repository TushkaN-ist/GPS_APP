#requires -Version 7.2
param(
    [string]$Game='Russia/GPS_VEC',
    [string]$Engine='Exporter/engine/map_export.exe',
    [string]$Native='Exporter/engine/native',
    [switch]$Install
)
$ErrorActionPreference='Stop'
Push-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
try {
    $folder=Join-Path $Game 'maps/osm-krym'
    $work='build/ferries/crimea'
    $source='data/osm/russia/crimea-full.osm.pbf'
    $patch='data/patches/crimea-a290-193770613.osc'
    $pbf="$work/crimea-a290.osm.pbf"
    $map=Get-Item -LiteralPath "$folder/map.bin"
    $meta=[IO.File]::ReadAllBytes($map.FullName)
    if ($meta.Length -ne 112 -or [Text.Encoding]::ASCII.GetString($meta,0,4) -ne 'WLD1' -or
        [BitConverter]::ToInt32($meta,4) -ne 1 -or $meta[80] -ne 0) {
        throw 'Expected a standalone WLD1 map for Crimea'
    }
    $lat=[BitConverter]::ToDouble($meta,8).ToString('R',[CultureInfo]::InvariantCulture)
    $lon=[BitConverter]::ToDouble($meta,16).ToString('R',[CultureInfo]::InvariantCulture)
    $scale=[BitConverter]::ToDouble($meta,24)
    if ($lat -ne '45.3549595' -or $lon -ne '34.58072835' -or [math]::Abs($scale-78225.96253945972) -gt 0.000001) {
        throw 'The map projection does not match the December 2026 Crimea snapshot'
    }
    if (!$Install) {
        New-Item -Path $work -ItemType Directory -Force | Out-Null
        & $Engine update_ways $source $patch $pbf
        if ($LASTEXITCODE) {throw 'Failed to update A-290 ways'}
        & $Engine region_graph --wide --max-segment 300 --center $lat $lon --out $work $pbf
        if ($LASTEXITCODE) {throw 'Road extraction failed'}
        foreach ($mode in 1,2,4) {
            & "$Native/region_ch.exe" --wide "$work/raw.bin" $mode "$work/profile.raw"
            if ($LASTEXITCODE) {throw "Routing failure for mode $mode"}
            & "$Native/pack_roads.exe" "$work/profile.raw" "$work/roads$mode.bin"
            if ($LASTEXITCODE) {throw "Road compression failed for mode $mode"}
        }
    }

    # Check all three outputs and the descriptor before replacing any installed file.
    $files=foreach ($mode in 1,2,4) {
        $file=Get-Item -LiteralPath "$work/roads$mode.bin"
        $reader=[IO.BinaryReader]::new($file.OpenRead())
        try {
            if ($file.Length -le 32 -or $file.Length -gt [int]::MaxValue -or
                [Text.Encoding]::ASCII.GetString($reader.ReadBytes(4)) -ne 'MCZ2' -or
                $reader.ReadUInt32() -ne 1 -or $reader.ReadUInt32() -ne $mode) {
                throw "Invalid MCZ2 file $file"
            }
        } finally { $reader.Dispose() }
        [pscustomobject]@{File=$file;Hash=(Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash}
    }
    $stamp=@((Get-FileHash -LiteralPath $map.FullName -Algorithm SHA256).Hash) + $files.Hash
    if (!$Install) {
        $stamp | Set-Content -LiteralPath "$work/roads.sha256" -Encoding ascii
        Write-Host "Road profiles ready in $work"
        return
    }
    if (($stamp -join ' ') -ne ((Get-Content -LiteralPath "$work/roads.sha256") -join ' ')) {
        throw 'Road profiles or map descriptor changed since build'
    }
    foreach ($row in $files) {
        $target=Join-Path $folder $row.File.Name
        if ((Test-Path -LiteralPath $target) -and (Get-FileHash -LiteralPath $target).Hash -eq $row.Hash) { continue }
        $tmp="$target.$([guid]::NewGuid().ToString('N')).tmp"
        try {
            [IO.File]::Copy($row.File.FullName,$tmp)
            if ((Get-FileHash -LiteralPath $tmp).Hash -ne $row.Hash) {throw "Copy failed for $target"}
            [IO.File]::Move($tmp,$target,$true)
        } finally {
            if (Test-Path -LiteralPath $tmp) {Remove-Item -LiteralPath $tmp}
        }
    }
    Write-Host 'Rebuild the border graph against the installed road profiles.'
} finally {
    Pop-Location
}
