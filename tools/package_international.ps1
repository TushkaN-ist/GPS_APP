#requires -Version 7.2
# Only ship explicit public files. Leave installed GPS state, settings,
# downloaded timetables and private voice packs out of the archives.
param([string]$Game='build/international/game/GPS_VEC',
      [string]$Output='releases/International',
      [ValidateSet('Belarus','Kazakhstan','International-Borders')]
      [string[]]$Packages=@('Belarus','Kazakhstan','International-Borders'))
$ErrorActionPreference='Stop'
Push-Location (Split-Path -Parent $PSScriptRoot)
try {
    $game=(Get-Item -LiteralPath $Game).FullName
    $dest=(New-Item -ItemType Directory -Force $Output).FullName
    $maps=@{
        Belarus=@('osm-belarus')
        Kazakhstan=@('osm-kazakhstan-zapad','osm-kazakhstan-severo-vostok','osm-kazakhstan-yugo-vostok')
    }
    foreach($package in $Packages){
        $filename="GPS-PSP-$package-0.21.zip"
        $paths=if ($package -eq 'International-Borders'){
            'EBOOT.PBP'
            'OFL.txt'
            'links/BORDERS-LICENSE.txt'
            'links/countries.tsv'
            foreach($s in '','winter/'){
                foreach($mask in 0..7){
                    $opt=if ($mask){"opt$mask/"}else{''}
                    foreach($m in 1,2,4){"links/$s${opt}borders$m.bin"}
                }
            }
        } else {
            foreach($name in $maps[$package]){
                $base="maps/$name"
                foreach($file in 'name.txt','MAP-LICENSE.txt','map.bin','tiles.bin','tiles.nam','tiles.lbl','addresses.bin','transit.bin'){
                    "$base/$file"
                }
                if(Test-Path -LiteralPath "$game/$base/parking.bin"){"$base/parking.bin"}
                foreach($m in 1,2,4){"$base/roads$m.bin";"$base/opt$m.bin"}
                if(Test-Path -LiteralPath "$game/$base/seasons.bin"){
                    "$base/seasons.bin"
                    foreach($m in 1,2,4){
                        if(Test-Path -LiteralPath "$game/$base/winter/roads$m.bin"){
                            "$base/winter/roads$m.bin";"$base/winter/opt$m.bin"
                        }
                    }
                }
            }
        }
        $items=[ordered]@{'UPDATE-International.txt'=(Get-Item docs/UPDATE-International.txt).FullName}
        foreach($file in $paths){
            $f=Get-Item -LiteralPath "$game/$file"
            if(!$f.Length){throw "Missing or empty $file"}
            $items.Add("GPS_VEC/$file",$f.FullName)
        }
        $tmp="$dest/$filename.$([guid]::NewGuid().ToString('N')).tmp"
        $archive=[IO.Compression.ZipFile]::Open($tmp,'Create')
        try {
            foreach($entry in $items.Keys){
                $level=if ($entry -match '/(?:roads[124]|opt[124]|tiles)\.bin$'){'NoCompression'}else{'Optimal'}
                [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile(
                    $archive,$items[$entry],$entry,[IO.Compression.CompressionLevel]$level)
            }
        } finally { $archive.Dispose() }
        $zip=[IO.Compression.ZipFile]::OpenRead($tmp)
        try {
            if ($zip.Entries.Count -ne $items.Count){throw "File count mismatch in $filename"}
            foreach($entry in $items.Keys){
                $stream=$zip.GetEntry($entry).Open()
                try {
                    $hash=(Get-FileHash -InputStream $stream -Algorithm SHA256).Hash
                    if($hash -ne (Get-FileHash -LiteralPath $items[$entry]).Hash){throw "Archive mismatch $entry"}
                } finally { $stream.Dispose() }
            }
        } finally { $zip.Dispose() }
        [IO.File]::Move($tmp,"$dest/$filename",$true)
        Write-Host "$filename verified $($items.Count) entries, $((Get-Item "$dest/$filename").Length) bytes"
    }
    $sums=foreach($name in 'Belarus','Kazakhstan','International-Borders'){
        $filename="GPS-PSP-$name-0.21.zip"
        if(Test-Path -LiteralPath "$dest/$filename"){
            $hash=(Get-FileHash -LiteralPath "$dest/$filename").Hash.ToLowerInvariant()
            "$hash  $filename"
        }
    }
    $sums | Set-Content -LiteralPath "$dest/SHA256SUMS.txt" -Encoding ascii
} finally {Pop-Location}
