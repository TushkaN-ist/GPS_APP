#requires -Version 7.2
# Install only generated routing files. Preserve the maps, voices and user data.
param([string]$Source='build/options/stage/GPS_VEC',
      [string]$Game='Russia/GPS_VEC',
      [string]$Atlas='Vector/GPS_VEC',
      [switch]$Borders)
$ErrorActionPreference='Stop'
Push-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
try {
    $base=(Get-Item -LiteralPath $Source).FullName
    function Copy-VerifiedFile($file,$path) {
        [IO.Directory]::CreateDirectory((Split-Path -Parent $path)) | Out-Null
        $tmp="$path.$([Guid]::NewGuid().ToString('N')).tmp"
        try {
            [IO.File]::Copy($file,$tmp)
            if ((Get-FileHash -LiteralPath $file).Hash -ne (Get-FileHash -LiteralPath $tmp).Hash) {throw "Copy failed: $path"}
            [IO.File]::Move($tmp,$path,$true)
        } finally { if (Test-Path -LiteralPath $tmp) {Remove-Item -LiteralPath $tmp} }
    }
    function Read-Header($path,$len) {
        $reader=[IO.BinaryReader]::new([IO.File]::OpenRead($path))
        try {
            [Text.Encoding]::ASCII.GetString($reader.ReadBytes(4))
            for ($i=1;$i -lt $len;$i++) {$reader.ReadUInt32()}
        } finally {$reader.Dispose()}
    }
    function Test-BorderIndex($file,$mask,$mode,$winter) {
        $reader=[IO.BinaryReader]::new($file.OpenRead())
        try {
            $magic=[Text.Encoding]::ASCII.GetString($reader.ReadBytes(4))
            if ($magic -notin 'BDR1','BDR2' -or $reader.ReadUInt32() -ne $mode) {return $false}
            $n=$reader.ReadUInt32()
            if ($n -notin (1..128) -or $reader.ReadUInt32() -notin (1..16384) -or
                $reader.ReadUInt32() -ne $file.Length) {return $false}
            for ($i=0;$i -lt $n;$i++) {
                $reader.BaseStream.Position=116+96*$i
                if ($reader.ReadUInt32() -ne 2*$mask+[int]$winter) {return $false}
            }
            return $true
        } finally {$reader.Dispose()}
    }
    $list=foreach($file in Get-ChildItem -LiteralPath $base -File -Recurse -Filter '*.bin') {
        $rel=[IO.Path]::GetRelativePath($base,$file.FullName).Replace('\','/')
        if ($Borders) {
            if ($rel -notmatch '^links/(winter/)?opt([1-7])/borders([124])\.bin$') {continue}
            if (!(Test-BorderIndex $file ([int]$Matches[2]) ([int]$Matches[3]) ([bool]$Matches[1]))) {
                throw "Incompatible index: $rel"
            }
        } elseif ($rel -notmatch '^(links/m5|maps/osm-[a-z0-9-]+)/((winter/)?opt[124]\.bin|transit\.bin)$') {continue}
        $targets=@($Game)
        if ($Atlas -and $rel.StartsWith('links/m5/')) {$targets+=$Atlas}
        foreach($dest in $targets) {
            $root=(Get-Item -LiteralPath $dest).FullName
            if ($rel -match 'opt([124])\.bin$') {
                $mode=[int]$Matches[1]
                $road=Get-Item -LiteralPath "$root/$($rel -replace 'opt([124])\.bin$','roads$1.bin')"
                $opt=Read-Header $file.FullName 8
                $mc=Read-Header $road.FullName 6
                if ($mc[0] -ne 'MCZ2' -or $mc[1] -ne 1 -or $mc[2] -ne $mode -or
                    $opt[0] -ne 'OPT1' -or $opt[1] -ne 1 -or $opt[2] -ne $mode -or
                    $opt[3] -ne $mc[5] -or $opt[4] -ne $road.Length -or $opt[5] -ne $mc[4] -or
                    $opt[6] -ne $file.Length -or $opt[7] -ne [Math]::Ceiling(($mc[5]-$mc[4])/4096)) {throw "Mismatch: $rel"}
            } elseif (!$Borders) {
                $map="$(Split-Path -Parent $rel)/map.bin"
                $reference=if (Test-Path -LiteralPath "$base/$map") {"$base/$map"} else {"$Game/$map"}
                if ((Read-Header $file.FullName 1) -ne 'TRN1' -or
                    (Get-FileHash -LiteralPath $reference).Hash -ne
                    (Get-FileHash -LiteralPath "$root/$map").Hash) {throw "Bad transport data: $rel"}
            }
            [pscustomobject]@{Source=$file.FullName;Destination="$root/$rel"}
        }
    }
    if (!$list -or ($Borders -and $list.Count -ne 42)) {throw 'Incomplete routing data'}
    foreach($item in $list) {Copy-VerifiedFile $item.Source $item.Destination}
    Write-Output "Installed $($list.Count) files"
} finally {Pop-Location}
