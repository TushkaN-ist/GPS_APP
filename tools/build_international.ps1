#requires -Version 7.2
# Clone immutable Russian map resources by hard link into a separate PSP
# installation. Never write into a linked data file or into the source game.
param(
    [ValidateSet('Nodes','Select','Base','Countries','Add','Names','Graph','Verify','All')][string]$Stage='All',
    [string]$Work='build/international',
    [string]$BaseGame='Russia/GPS_VEC',
    [string]$Game='build/international/game/GPS_VEC',
    [string]$Engine,
    [string]$App='build/international/app/GPS_APP/EBOOT.PBP',
    [ValidateRange(1,8)][int]$Jobs=4,
    [ValidateSet('All','Summer','Winter')][string]$Season='All',
    [ValidateSet(1,2,4)][int[]]$Modes=@(1,2,4),
    [ValidateRange(0,7)][int[]]$Options=0..7,
    [ValidateSet('by','kz')][string[]]$Include=@('by','kz'),
    [switch]$ReuseProfiles
)
$ErrorActionPreference='Stop'
Push-Location (Split-Path -Parent $PSScriptRoot)
try {
    $root=$pwd.Path
    $work=[IO.Path]::GetFullPath($Work,$root)
    $baseGame=(Get-Item -LiteralPath $BaseGame).FullName
    $game=[IO.Path]::GetFullPath($Game,$root)
    if($game -eq $baseGame -or $game.StartsWith("$baseGame\",[StringComparison]::OrdinalIgnoreCase)){
        throw 'Use an independent international installation'
    }
    $manifest="$work/manifest.tsv"
    $countries=@('by','kz')
    $sources=Import-Csv data/international.tsv -Delimiter ([char]9)
    $names=@('osm-belarus','osm-kazakhstan-zapad','osm-kazakhstan-yugo-vostok','osm-kazakhstan-severo-vostok')
    $maps=@(foreach($id in $countries){Import-Csv "$work/$id/manifest.tsv" -Delimiter ([char]9)})
    if ($maps.Count -ne $names.Count -or (Compare-Object $names $maps.network -CaseSensitive)){throw 'Invalid map list'}
    if ($Stage -in 'All','Nodes','Names','Graph') {
        if (!$Engine) {$Engine=& ./tools/build_maps.ps1}
        $engine=(Get-Item -LiteralPath $Engine).FullName
    }
    if ($Stage -in 'All','Nodes'){
        if (!(Test-Path build/borders/manifest.tsv)){& ./tools/border_sources.ps1 -Game $baseGame -Engine $engine}
        $ru=Import-Csv build/borders/manifest.tsv -Delimiter ([char]9)
        if ($ru.Count -ne 93 -or ($ru.network|Sort-Object -Unique).Count -ne 87) {throw 'Expected Russia 0.21'}
        $rows=@($ru)+$maps
        $rows|Export-Csv $manifest -Delimiter ([char]9) -UseQuotes Never -Encoding utf8NoBOM
        $cache="$root/build/borders/cache"
        for($i=0;$i -lt $rows.Count;$i++){
            $src=Get-Item -LiteralPath $rows[$i].file
            $stamp=Join-Path $cache ('{0:d3}-{1}/done' -f $i,$rows[$i].network)
            $key="$($src.FullName)`t$($src.Length)`t$($src.LastWriteTimeUtc.Ticks)"
            if ((Test-Path -LiteralPath $stamp) -and [IO.File]::ReadAllText($stamp) -ceq $key) {continue}
            & $engine border_nodes scan $manifest $cache $i
            if ($LASTEXITCODE){throw "Scan failed for $src"}
        }
        & $engine border_nodes join $manifest $cache "$work/pairs.bin"
        if ($LASTEXITCODE){throw 'Cannot match OSM nodes'}
        & $engine border_nodes pick $manifest "$work/pairs.bin" "$work/all.tsv" >"$work/summary.tsv"
        if ($LASTEXITCODE){throw 'Cannot select OSM nodes'}
    }
    if ($Stage -in 'All','Nodes','Select'){
        $rows=Import-Csv "$work/all.tsv" -Delimiter ([char]9)
        $links=foreach($r in $rows) {
            # For country changes only, prefer through roads. Tracks and
            # local access roads in overlapping extracts are poor seams.
            $a=$r.a -in $names
            $b=$r.b -in $names
            if (($a -xor $b) -and [int]$r.class -lt 4) {continue}
            $r
        }
        $links|Export-Csv "$work/candidates.tsv" -Delimiter ([char]9) -UseQuotes Never -Encoding utf8NoBOM
        $new=@($links|Where-Object {$_.a -in $names -or $_.b -in $names})
        $new|Export-Csv "$work/new-links.tsv" -Delimiter ([char]9) -UseQuotes Never -Encoding utf8NoBOM
        Write-Host "Selected $($new.Count) additional candidate nodes across $(($new|Group-Object a,b).Count) pairs"
    }
    function Add-MapTree([string]$from,[string]$to) {
        $src=(Get-Item -LiteralPath $from).FullName
        foreach($file in Get-ChildItem -LiteralPath $src -File -Recurse){
            $rel=[IO.Path]::GetRelativePath($src,$file.FullName)
            if ($rel -notmatch '(^|[\\/])(name\.txt|[A-Z-]+\.txt|(?:area|map|addresses|opt[124]|roads[124]|seasons|transit|parking|schedule|scheduled|railtime)\.bin|tiles\.(?:bin|lbl|nam))$') {continue}
            $out=Join-Path $to $rel
            [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($out))
            if(Test-Path -LiteralPath $out){throw "Use an empty destination: $out"}
            if ($file.Extension -eq '.txt') {Copy-Item -LiteralPath $file.FullName -Destination $out}
            else {New-Item -ItemType HardLink -Path $out -Target $file.FullName|Out-Null}
        }
    }
    if ($Stage -in 'All','Base'){
        if (Test-Path -LiteralPath $game) {throw "Use a fresh destination: $game"}
        $pbp=(Get-Item -LiteralPath $App).FullName
        [void][IO.Directory]::CreateDirectory($game)
        Copy-Item -LiteralPath $pbp -Destination "$game/EBOOT.PBP"
        foreach($name in 'CC-BY-SA-3.0.txt','OFL.txt','VOICE-LICENSE.txt','voice_en.bin','voice_ru.bin','languages'){
            Copy-Item -LiteralPath "$baseGame/$name" -Destination $game -Recurse
        }
        Add-MapTree "$baseGame/maps" "$game/maps"
        Add-MapTree "$baseGame/links/m5" "$game/links/m5"
        $notice=Get-Content 'docs/BORDERS-LICENSE.txt' -Raw
        $notice+="`nAdditional OSM extracts by Geofabrik, 2026-12-26`n"
        foreach ($s in $sources){$notice+="$($s.url)`nSHA-256 $($s.sha256)`n"}
        Set-Content -LiteralPath "$game/links/BORDERS-LICENSE.txt" -Value $notice -Encoding utf8NoBOM
    }
    if ($Stage -in 'All','Countries','Base'){
        $networks=Import-Csv $manifest -Delimiter ([char]9) | Select-Object -ExpandProperty network -Unique
        if ($networks.Count -ne 91) {throw 'Expected 91 networks'}
        $groups=foreach($n in $networks){
            $cc=if($n -eq 'osm-belarus'){'BY'}elseif($n -like 'osm-kazakhstan-*'){'KZ'}else{'RU'}
            [pscustomobject]@{network=$n;country=$cc}
        }
        $groups | Export-Csv "$game/links/countries.tsv" -Delimiter ([char]9) -UseQuotes Never -Encoding utf8NoBOM
    }
    if ($Stage -in 'All','Add'){
        if (!(Test-Path -LiteralPath "$game/links/m5/map.bin")){throw 'Stage Base is missing'}
        foreach($r in $maps){
            $country=if($r.network -eq 'osm-belarus'){'by'}else{'kz'}
            if ($country -notin $Include){continue}
            $src="$work/$country/GPS_VEC/maps/$($r.network)"
            $dest="$game/maps/$($r.network)"
            foreach($key in 'map.bin','name.txt','addresses.bin','roads1.bin','roads2.bin','roads4.bin','opt1.bin','opt2.bin','opt4.bin','tiles.bin','tiles.nam','tiles.lbl','MAP-LICENSE.txt'){
                if(!(Test-Path -LiteralPath "$src/$key" -PathType Leaf)){throw "Missing $src/$key"}
            }
            Add-MapTree $src $dest
            $s=$sources|Where-Object country -eq $country
            Add-Content -LiteralPath "$dest/MAP-LICENSE.txt" -Value "`nGeofabrik`n$($s.url)`nSHA-256 $($s.sha256)" -Encoding utf8NoBOM
        }
    }
    if ($Stage -in 'All','Names') {
        # The published 0.21 exporter predates the additional Kazakh glyphs.
        # The CLI swaps the dictionary by rename, leaving the source copy intact.
        foreach ($map in $maps | Where-Object network -like 'osm-kazakhstan-*') {
            $dictionary="$game/maps/$($map.network)/tiles.nam"
            if (!(Test-Path -LiteralPath $dictionary)) {throw "Missing $dictionary"}
            & $engine street_names --restore --out $dictionary $map.file
            if ($LASTEXITCODE){throw "Cannot update $dictionary"}
        }
    }
    if ($Stage -in 'All','Graph','Verify') {
        if (@(Get-ChildItem "$game/maps" -Directory).Count -ne 98) {throw 'Expected 98 maps'}
        foreach ($name in $names) { if (!(Test-Path -LiteralPath "$game/maps/$name/map.bin")){throw "Not installed: $name"} }
    }
    if ($Stage -in 'All','Graph'){
        $reuse=@()
        if ($ReuseProfiles){ $reuse=@('--reuse-from',"$baseGame/links") }
        & $engine border_graph $game "$work/candidates.tsv" "$game/links" --ferries $manifest data/ferries.tsv @reuse --batch $Jobs $Season ($Modes -join ',') ($Options -join ',')
        if ($LASTEXITCODE){throw 'International graph generation failed'}
    }
    if ($Stage -in 'All','Verify'){
        dotnet build tests/BorderVerify/BorderVerify.csproj -c Release --artifacts-path "$work/verify" --nologo
        if($LASTEXITCODE){throw 'Cannot build verifier'}
        foreach ($key in 'Summer','Winter'){
            if ($Season -notin 'All',$key){continue}
            foreach ($mask in $Options){
                $dir="$game/links"
                $extra=@()
                if($key -eq 'Winter'){$dir+='/winter'; $extra+='--winter'}
                if($mask -ne 0){$dir+="/opt$mask"; $extra+=@('--options',$mask)}
                foreach ($mode in $Modes){
                    dotnet "$work/verify/bin/BorderVerify/release/BorderVerify.dll" $game $dir "$work/checked/$key/$mask" $mode @extra
                    if($LASTEXITCODE){throw "Verify failed: $key $mask $mode"}
                }
            }
        }
    }
} finally {Pop-Location}
