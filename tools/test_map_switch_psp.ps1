#requires -Version 7.2
# Map selection stress test using an isolated PPSSPP Memory Stick.
param(
    [string]$Game='Vector/GPS_VEC',
    [string]$Engine='Exporter/engine/map_export.exe',
    [string]$Pbf='data/osm/russia/ingushetia_republic.osm.pbf',
    [string]$LargeMaps,
    [string]$PspDev='G:/pspsdk_n',
    [string]$Emulator='.local/emu/PPSSPPWindows64.exe',
    [int]$TimeoutSeconds=180,
    [switch]$NoBuild
)
$ErrorActionPreference='Stop'
$oldPath=$env:PATH
$oldDev=$env:PSPDEV
Push-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
try {
    $base=(New-Item -ItemType Directory -Force 'build/switch').FullName
    $work=(New-Item -ItemType Directory "$base/$([guid]::NewGuid().ToString('N'))").FullName
    $build='build/switch/psp'
    $root=(Get-Item -LiteralPath $Game).FullName
    $dir="$work/game"
    $stick="$work/stick"
    New-Item -ItemType Directory "$dir/languages","$stick/PSP/SYSTEM"|Out-Null
    Write-Host "Reports in $work"
    $files=@{}
    $files["$dir/voice_ru.bin"]="$root/voice_ru.bin"
    foreach ($subdir in 'maps/moscow','maps/tolyatti','links/m5','links/m5/winter') {
        $dst=New-Item -ItemType Directory -Path "$dir/$subdir"
        foreach ($file in Get-ChildItem -LiteralPath "$root/$subdir" -File) {
            if ($file.Name -in 'map.bin','name.txt','area.bin','addresses.bin','tiles.bin','tiles.lbl','tiles.nam','tiles.trk',
                'roads1.bin','roads2.bin','roads4.bin','opt1.bin','opt2.bin','opt4.bin','seasons.bin',
                'transit.bin','scheduled.bin','schedule.bin','railtime.bin') {
                $files["$($dst.FullName)/$($file.Name)"]=$file.FullName
            }
        }
    }
    # A standalone WLD1 has its own directory, even when the coordinates
    # match the M5 atlas. Only modify the private copy of the descriptor.
    $folder=(New-Item -ItemType Directory -Path "$dir/maps/osm-solo").FullName
    $descriptor=[IO.File]::ReadAllBytes("$root/maps/tolyatti/map.bin")
    if ($descriptor.Length -ne 112) {throw 'Expected a WLD1 descriptor'}
    [Array]::Clear($descriptor,80,32)
    [IO.File]::WriteAllBytes("$folder/map.bin",$descriptor)
    Set-Content -LiteralPath "$folder/name.txt" -Encoding ASCII -Value "Standalone"
    $files["$folder/addresses.bin"]="$root/maps/tolyatti/addresses.bin"
    foreach ($name in 'tiles.bin','tiles.lbl','tiles.trk','tiles.nam','roads1.bin','roads2.bin','roads4.bin') {
        if (Test-Path -LiteralPath "$root/links/m5/$name") {
            $files["$folder/$name"]="$root/links/m5/$name"
        }
    }
    # Use the actual export worker with a small region, both on default
    # settings and with an artificially low limit to exercise volume changes.
    foreach ($name in 'Single','Vol') {
        $job=@{ name=$name; inputs=@((Get-Item -LiteralPath $Pbf).FullName); output="$work/export" }
        if ($name -eq 'Vol') { $job.volumeMiB=1 }
        $job | ConvertTo-Json | Set-Content -LiteralPath "$work/job.json" -Encoding utf8NoBOM
        & $Engine --config "$work/job.json"
        if ($LASTEXITCODE) {throw 'Failed to generate test map'}
        & $Engine verify "$work/export/GPS_VEC/maps/osm-$($name.ToLowerInvariant()).gpsmap"
        if ($LASTEXITCODE) {throw 'Failed to verify test map'}
    }
    Copy-Item "$work/export/GPS_VEC/maps/*.gpsmap*" -Destination "$dir/maps"
    if (!(Test-Path "$dir/maps/osm-vol.gpsmap.003")) {throw 'Test map must span three or more volumes'}
    Copy-Item -LiteralPath "$dir/maps/osm-vol.gpsmap" -Destination "$dir/maps/incomplete.gpsmap"
    # Optional stress set. Use existing regional data as 11 independent
    # views. The last must start beyond 4 GiB in the logical payload.
    if ($LargeMaps) {
        $regions=Get-ChildItem -LiteralPath $LargeMaps -Directory -Filter 'osm-*' | ForEach-Object {
            $size=(Get-ChildItem -LiteralPath $_.FullName -Recurse -File | Measure-Object Length -Sum).Sum
            [pscustomobject]@{Path=$_.FullName; Size=$size}
        } | Sort-Object Size -Descending | Select-Object -First 11
        if ($regions.Count -ne 11) {throw 'Expected at least 11 regional maps'}
        $part=0
        foreach ($region in $regions) {
            $part++
            foreach ($item in Get-ChildItem -LiteralPath $region.Path -Recurse -File) {
                $relative=[IO.Path]::GetRelativePath($region.Path,$item.FullName)
                $path="$work/input/p$($part.ToString('00'))/$relative"
                New-Item -ItemType Directory -Force -Path (Split-Path -Parent $path) | Out-Null
                $files[$path]=$item.FullName
            }
        }
    }
    try {
        foreach ($target in $files.Keys) {
            New-Item -ItemType HardLink -Path $target -Target $files[$target] | Out-Null
        }
        if ($LargeMaps) {
            $archive="$dir/maps/osm-large.gpsmap"
            & $Engine pack "$work/input" $archive
            if ($LASTEXITCODE) {throw 'Packing large map failed'}
            & $Engine verify $archive
            if ($LASTEXITCODE) {throw 'Verifying large map failed'}
            $reader=[IO.BinaryReader]::new([IO.File]::OpenRead($archive))
            try {
                $reader.BaseStream.Position=32
                $n=$reader.ReadUInt32()
                $reader.BaseStream.Position=48
                $offset=0
                for ($i=0;$i -lt $n;$i++) {
                    $name=[Text.Encoding]::ASCII.GetString($reader.ReadBytes(64)).TrimEnd([char]0)
                    $pos=$reader.ReadInt64()
                    if ($name -eq 'p11/map.bin') { $offset=$pos }
                    $null=$reader.ReadInt64()
                }
                if ($offset -lt 4GB) {throw 'Expected a map beyond 4 GiB'}
                Write-Host "p11/map.bin logical offset $offset"
            } finally { $reader.Dispose() }
        }
        $env:PSPDEV=$PspDev
        $env:PATH="$PspDev/bin;$oldPath"
        if(!$NoBuild){
            & make -s -W Makefile BENCH=16
            if ($LASTEXITCODE){throw 'Map switch PSP test build failed'}
        }
        Copy-Item -LiteralPath "$build/GPS_APP/EBOOT.PBP" -Destination $dir
        Set-Content -LiteralPath "$stick/PSP/SYSTEM/ppsspp.ini" -Encoding ASCII -Value @"
[Sound]
GameVolume = 0
[Graphics]
FrameSkip = 0
AutoFrameSkip = False
InternalResolution = 1
[SystemParam]
PSPModel = 0
"@
        $file=Get-Item -LiteralPath $Emulator
        $arguments=@('--windowed','--graphics=directx11','--no-save-config','--no-recent',
            "--memstick=""$stick""",'--xres=480','--yres=272',"--log=""$stick/ppsspp.log""",
            '--loglevel=4',"""$dir/EBOOT.PBP""")
        $proc=Start-Process -FilePath $file.FullName -WorkingDirectory $file.DirectoryName -WindowStyle Hidden -ArgumentList $arguments -PassThru
        try {
            $deadline=[DateTime]::UtcNow.AddSeconds($TimeoutSeconds)
            while (!$proc.HasExited -and [DateTime]::UtcNow -lt $deadline) {
                if (Test-Path "$stick/switch.txt") {break}
                Start-Sleep -Milliseconds 500
            }
        } finally {
            if (!$proc.WaitForExit(1500)) {
                $null=$proc.CloseMainWindow()
                if (!$proc.WaitForExit(5000)) {Write-Warning "PPSSPP test window is still running (PID $($proc.Id))."}
            }
            $proc.Dispose()
        }
        $summary=Get-Content -LiteralPath "$stick/switch.txt"
        $summary
        if ($summary[-1] -notmatch ' failures=0$') {throw 'Failed map selection test'}
        if ($LargeMaps -and !($summary -match 'osm-large.gpsmap/p11/map.bin ok=1')) {throw 'Missing large map test'}
    } finally {
        foreach ($target in $files.Keys) {
            if(Test-Path -LiteralPath $target){Remove-Item -LiteralPath $target}
        }
        if ($LargeMaps) {
            Get-ChildItem -LiteralPath "$dir/maps" -File -Filter 'osm-large.gpsmap*' | Remove-Item
        }
    }
} finally {
    $env:PATH=$oldPath
    $env:PSPDEV=$oldDev
    Pop-Location
}
