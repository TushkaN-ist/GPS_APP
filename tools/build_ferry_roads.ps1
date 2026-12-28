#requires -Version 7.2
# Rebuild only affected routing profiles. The current WLD1 projection and
# the road segment length used by the desktop exporter must be preserved.
param([string]$Game='Russia/GPS_VEC',[string]$Engine='Exporter/engine/map_export.exe',
      [string]$Manifest='build/borders/manifest.tsv',[string]$Work='build/ferries/roads',
      [string]$Native='Exporter/engine/native',[switch]$Install,
      [string[]]$Networks=@('osm-yakutiya-yug','osm-yakutiya-vostok','osm-magadanskaya-oblast','osm-chukotka-zapad',
        'osm-yakutiya-severo-zapad','osm-yakutiya-severo-vostok','osm-yakutiya-yugo-zapad','osm-chukotka-vostok'))
$ErrorActionPreference='Stop'
Push-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
try {
    $rows=Import-Csv $Manifest -Delimiter ([char]9)
    foreach($network in ($Networks -split ',')){
        if ($network -notmatch '^osm-[a-z0-9-]+$') { throw 'Invalid road network' }
        $folder=Join-Path $Game "maps/$network"
        $files=@($rows|Where-Object network -eq $network|ForEach-Object file)
        if ($files.Count -ne 1){throw "Missing or ambiguous source for $network"}
        $raw=Join-Path $Work $network
        $meta=[IO.File]::ReadAllBytes((Resolve-Path "$folder/map.bin"))
        if ($meta.Length -ne 112 -or [Text.Encoding]::ASCII.GetString($meta,0,4) -ne 'WLD1'){throw "Wrong projection $network"}
        $lat=[BitConverter]::ToDouble($meta,8).ToString('R',[CultureInfo]::InvariantCulture)
        $lon=[BitConverter]::ToDouble($meta,16).ToString('R',[CultureInfo]::InvariantCulture)
        if(!$Install){
            New-Item -ItemType Directory -Force $raw|Out-Null
            & $Engine region_graph --wide --max-segment 300 --no-winter --center $lat $lon --out $raw $files[0]
            if($LASTEXITCODE){throw "Road extraction failed for $network"}
            foreach($mode in 1,2,4){
                & "$Native/region_ch.exe" --wide "$raw/raw.bin" $mode "$raw/profile.raw"
                if($LASTEXITCODE){throw "Routing failure in $network"}
                & "$Native/pack_roads.exe" "$raw/profile.raw" "$raw/roads$mode.bin"
                if($LASTEXITCODE){throw "Compression failed for $network"}
            }
            Set-Content -LiteralPath "$raw/projection.txt" -Value "$lat $lon" -Encoding ascii
            continue
        }
        if((Get-Content "$raw/projection.txt") -ne "$lat $lon"){throw "Projection changed for $network"}
        foreach($mode in 1,2,4){
            $file=Get-Item "$raw/roads$mode.bin"
            $target=Join-Path $folder $file.Name
            $reader=[IO.BinaryReader]::new($file.OpenRead())
            try {
                if([Text.Encoding]::ASCII.GetString($reader.ReadBytes(4)) -ne 'MCZ2' -or
                   $reader.ReadUInt32() -ne 1 -or $reader.ReadUInt32() -ne $mode){throw "Invalid MCZ2 $file"}
            } finally { $reader.Dispose() }
            $tmp="$target.$([guid]::NewGuid().ToString('N')).tmp"
            [IO.File]::Copy($file.FullName,$tmp)
            if((Get-FileHash $file.FullName).Hash -ne (Get-FileHash $tmp).Hash){throw "Copy failed for $file"}
            [IO.File]::Move($tmp,$target,$true)
        }
    }
} finally {Pop-Location}
