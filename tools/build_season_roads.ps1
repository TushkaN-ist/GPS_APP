#requires -Version 7.2
# Build into a separate game tree. Maps, labels, tiles and address books are
# read-only hardlinks. Never write into a linked file, even when re-running.
param(
    [ValidateSet('Prepare','Build','Assemble','Install')][string]$Stage='Build',
    [string]$Game='Russia/GPS_VEC', [string]$Work='build/winter',
    [string]$Manifest='build/borders/manifest.tsv', [string]$Plan='data/seasons.tsv',
    [string]$Engine='Exporter/engine/map_export.exe', [string]$Native='Exporter/engine/native',
    [string[]]$Networks, [ValidateRange(1,8)][int]$Jobs=4,
    [switch]$OriginalFerryRelease, [switch]$Reuse
)
$ErrorActionPreference='Stop'
Push-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
$prev=$env:OMP_NUM_THREADS
try {
    $root=(Get-Location).Path
    $game=(Get-Item -LiteralPath $Game).FullName
    $work=[IO.Path]::GetFullPath($Work,$root)
    $out=Join-Path $work 'stage/GPS_VEC'
    if($game -eq $out){throw 'Use a separate staging directory'}
    function Set-SeasonFile([string]$Source,[string]$Target) {
        [IO.Directory]::CreateDirectory((Split-Path -Parent $Target)) | Out-Null
        $tmp="$Target.$([guid]::NewGuid().ToString('N')).tmp"
        if ($Stage -eq 'Assemble') {
            # Same drive as the build and the input installation. Installation
            # below still copies and checks every changed file independently.
            New-Item -ItemType HardLink -Path $tmp -Target $Source|Out-Null
        } else {
            $hash=(Get-FileHash -LiteralPath $Source).Hash
            if((Test-Path -LiteralPath $Target) -and (Get-Item -LiteralPath $Source).Length -eq (Get-Item -LiteralPath $Target).Length -and
               (Get-FileHash -LiteralPath $Target).Hash -eq $hash){return}
            [IO.File]::Copy($Source,$tmp)
            if((Get-FileHash -LiteralPath $tmp).Hash -ne $hash){throw "Failed to copy $Source"}
        }
        [IO.File]::Move($tmp,$Target,$true)
    }
    if ($Stage -eq 'Prepare') {
        if(Test-Path -LiteralPath $out){throw "Choose a new -Work, staging directory exists: $out"}
        foreach ($file in Get-ChildItem -LiteralPath $game -File -Recurse) {
            $rel=[IO.Path]::GetRelativePath($game,$file.FullName)
            if ($rel -match '(^|[\\/])(winter[\\/]|seasons\.bin$|borders\d+\.bin$)') {continue}
            if ($rel -notmatch '^(maps|languages|links)[\\/]' -and $file.Name -ne 'EBOOT.PBP'){continue}
            $target=Join-Path $out $rel
            [IO.Directory]::CreateDirectory((Split-Path -Parent $target))|Out-Null
            New-Item -ItemType HardLink -Path $target -Target $file.FullName|Out-Null
        }
        Write-Host "Staged $out"
        return
    }
    if (!(Test-Path -LiteralPath "$out/EBOOT.PBP")) {throw 'Run -Stage Prepare first'}
    $rows=Import-Csv $Manifest -Delimiter ([char]9)
    $planRows=Import-Csv $Plan -Delimiter ([char]9)
    $queue=foreach ($row in $planRows) {
        $id=$row.network
        if ($Networks -and $id -notin ($Networks -split ',')){continue}
        if ($id -notmatch '^(osm-[a-z0-9-]+|m5)$') {throw "Invalid region $id"}
        $rel=if($id -eq 'm5'){'links/m5'}else{"maps/$id"}
        $paths=@($rows|Where-Object network -eq $id|ForEach-Object file)
        if (!$paths.Count) {throw "Unknown region $id"}
        if ($id -eq 'osm-krym') {throw 'Use the patched A-290 source for Crimea'}
        $summer=[int]$row.summer
        $winter=[int]$row.winter
        $mask=$summer -bor $winter
        if ($mask -notin 1..7) {throw "Invalid seasonal profile mask for $id"}
        if (!$OriginalFerryRelease){$summer=$winter=$mask}
        if ($OriginalFerryRelease -and (Test-Path "$game/$rel/seasons.bin")){throw "Not a pre-season release: $id"}
        foreach ($season in 'summer','winter'){
            $bits=if($season -eq 'winter'){$winter}else{$summer}
            if (!$bits){continue}
            $dest="$work/roads/$id/$season"
            $meta=[IO.File]::ReadAllBytes("$game/$rel/map.bin")
            if ($meta.Length -ne 112 -or [Text.Encoding]::ASCII.GetString($meta,0,4) -ne 'WLD1'){throw "Wrong projection $id"}
            $lat=[BitConverter]::ToDouble($meta,8).ToString('R',[CultureInfo]::InvariantCulture)
            $lon=[BitConverter]::ToDouble($meta,16).ToString('R',[CultureInfo]::InvariantCulture)
            $size=($paths|Get-Item|Measure-Object -Property Length -Sum).Sum
            [pscustomobject]@{id=$id;season=$season;bits=$bits;paths=$paths;dest=$dest;lat=$lat;lon=$lon;size=$size}
        }
    }
    if (!$queue) {throw 'No networks selected'}
    if ($Stage -eq 'Build') {
        $env:OMP_NUM_THREADS='2'
        $exe=(Get-Item -LiteralPath $Engine).FullName
        $native=(Get-Item -LiteralPath $Native).FullName
        # Put the two high-memory multi-input jobs far apart.
        $sorted=@($queue|Sort-Object size -Descending)
        $jobsToRun=@($sorted|Where-Object { $_.id -ne 'm5' -or $_.season -eq 'summer' })
        $jobsToRun+=@($sorted|Where-Object { $_.id -eq 'm5' -and $_.season -eq 'winter' })
        $errors=@($jobsToRun | ForEach-Object -Parallel {
            $item=$_
            $dest=$item.dest
            $ErrorActionPreference='Stop'
            try {
                $stamp="$($item.bits) $($item.lat) $($item.lon) $($item.season)"
                if ($using:Reuse -and (Test-Path "$dest/done") -and (Get-Content "$dest/done" -Raw).Trim() -eq $stamp) {
                    $done=(Get-Item "$dest/done").LastWriteTimeUtc
                    $newer=@($item.paths + $using:exe | Get-Item | Where-Object LastWriteTimeUtc -gt $done)
                    if (!$newer.Count) {return}
                }
                [IO.Directory]::CreateDirectory($dest)|Out-Null
                $log="$dest/road.log"
                $flag=if ($item.season -eq 'winter'){'--winter'}else{'--no-winter'}
                $paths=$item.paths
                Write-Host "$(Get-Date -Format HH:mm:ss) $dest ($($item.bits))"
                & $using:exe region_graph --wide --max-segment 300 $flag --center $item.lat $item.lon --out $dest @paths *> $log
                if ($LASTEXITCODE){throw "Graph extraction failed: $log"}
                foreach ($mode in 1,2,4) {
                    if (!($mode -band $item.bits)){continue}
                    & "$using:native/region_ch.exe" --wide "$dest/raw.bin" $mode "$dest/profile.raw" *>> $log
                    if($LASTEXITCODE){throw "Contraction failed: $log"}
                    & "$using:native/pack_roads.exe" "$dest/profile.raw" "$dest/roads$mode.bin" *>> $log
                    if($LASTEXITCODE){throw "Compression failed: $log"}
                }
                Set-Content "$dest/done" -Value $stamp -Encoding ascii
            } catch { "$dest : $_" }
        } -ThrottleLimit $Jobs)
        if ($errors.Count){throw ($errors -join [Environment]::NewLine)}
        return
    }
    if ($Stage -eq 'Install') {
        # Reject incomplete staging before changing the first live map.
        foreach ($id in ($queue.id|Sort-Object -Unique)) {
            $rel=if($id -eq 'm5'){'links/m5'}else{"maps/$id"}
            $meta=[IO.File]::ReadAllBytes("$out/$rel/seasons.bin")
            if ($meta.Length -ne 28 -or [Text.Encoding]::ASCII.GetString($meta,0,4) -ne 'SEAS') {throw "Invalid seasons for $id"}
            for ($i=0; $i -lt 6; $i++) {
                $length=[BitConverter]::ToUInt32($meta,4+4*$i)
                if ($i -ge 3 -and !$length) {continue}
                $prefix=if ($i -lt 3) {''} else {'winter/'}
                $file="$out/$rel/${prefix}roads$(1 -shl ($i%3)).bin"
                if ($length -lt 32 -or (Get-Item -LiteralPath $file).Length -ne $length){throw "Incomplete $file"}
            }
        }
    }
    foreach ($id in ($queue.id|Sort-Object -Unique)) {
        $rel=if($id -eq 'm5'){'links/m5'}else{"maps/$id"}
        $src="$game/$rel"
        $dst="$out/$rel"
        $raw="$work/roads/$id"
        if ($Stage -eq 'Assemble') {
            $sizes=[uint32[]]::new(6)
            $i=0
            foreach($mode in 1,2,4) {
                foreach($season in 'summer','winter'){
                    $f=$queue|Where-Object { $_.id -eq $id -and $_.season -eq $season -and ($mode -band $_.bits) }
                    $path="$src/roads$mode.bin"
                    if ($f){
                        if ((Get-Content "$raw/$season/done") -ne "$($f.bits) $($f.lat) $($f.lon) $season"){throw "Incomplete $raw/$season"}
                        $path="$raw/$season/roads$mode.bin"
                    }
                    $reader=[IO.BinaryReader]::new([IO.File]::OpenRead($path))
                    try {
                        if([Text.Encoding]::ASCII.GetString($reader.ReadBytes(4)) -ne 'MCZ2' -or
                           $reader.ReadUInt32() -ne 1 -or $reader.ReadUInt32() -ne $mode){throw "Invalid MCZ2 $path"}
                    } finally { $reader.Dispose() }
                    if ($season -eq 'summer') {
                        if($f) { Set-SeasonFile $path "$dst/roads$mode.bin" }
                        $sizes[$i]=(Get-Item -LiteralPath $path).Length
                    } elseif ((Get-Item -LiteralPath $path).Length -ne $sizes[$i] -or
                              (Get-FileHash -LiteralPath $path).Hash -ne (Get-FileHash -LiteralPath "$dst/roads$mode.bin").Hash) {
                        Set-SeasonFile $path "$dst/winter/roads$mode.bin"
                        $sizes[$i+3]=(Get-Item -LiteralPath $path).Length
                    }
                }
                $i++
            }
            $metaFile="$raw/season-$([guid]::NewGuid().ToString('N')).bin"
            $writer=[IO.BinaryWriter]::new([IO.File]::Open($metaFile,[IO.FileMode]::CreateNew))
            try {
                $writer.Write([Text.Encoding]::ASCII.GetBytes('SEAS'))
                foreach($value in $sizes){$writer.Write($value)}
            } finally { $writer.Dispose() }
            Set-SeasonFile $metaFile "$dst/seasons.bin"
            Write-Host "$id $sizes"
        } else {
            foreach($file in Get-ChildItem -LiteralPath $dst -Recurse -File | Where-Object Name -Match '^(seasons|roads[124])\.bin$') {
                $name=[IO.Path]::GetRelativePath($dst,$file.FullName)
                Set-SeasonFile $file.FullName "$src/$name"
                if($id -eq 'm5' -and $game -eq "$root\Russia\GPS_VEC"){
                    Set-SeasonFile $file.FullName "$root/Vector/GPS_VEC/links/m5/$name"
                }
            }
        }
    }
} finally {
    $env:OMP_NUM_THREADS=$prev
    Pop-Location
}
