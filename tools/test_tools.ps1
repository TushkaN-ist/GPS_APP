# All generated fixtures go under build/tests. No map data, voices or Python needed.
param([switch]$WithFreeType)
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $false
Push-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
try {
    & "$PSScriptRoot/build_tools.ps1" -WithFreeType:$WithFreeType
    $exe = (Resolve-Path -LiteralPath 'build/tools/GpsTools.exe').Path
    $root = Join-Path (Get-Location) 'build/tests/tool fixtures'
    $headers = "$root/src/psp/include"
    $game = "$root/Vector/GPS_VEC"
    $atlas = "$game/links/m5"
    New-Item -ItemType Directory -Force $headers,$atlas,"$root/docs","$root/assets","$root/build/tools" | Out-Null

    & $exe lang --out "$root/assets"
    if ($LASTEXITCODE -or (Get-FileHash "$root/assets/en.ini").Hash -ne (Get-FileHash assets/en.ini).Hash) {
        throw 'Regenerate the language template with GpsTools.exe lang'
    }
    'MSG(LABEL, "GPS %d %s", "GPS %d %s")' | Set-Content -LiteralPath "$headers/lang_strings.h"
    $expected = (Get-FileHash "$root/assets/en.ini").Hash
    foreach ($line in 'MSG(LABEL, "A", "B")','MSG(BAD, "%s %d", "%d %s")','MSG(BAD, "%d", "%n")','invalid') {
        $line | Set-Content -LiteralPath "$headers/lang_gps.h"
        $errorText = & $exe lang --root $root 2>&1
        if ($LASTEXITCODE -ne 1 -or "$errorText" -notmatch 'lang_gps.h' -or
            (Get-FileHash "$root/assets/en.ini").Hash -ne $expected) {
            throw "Language validation failed for $line"
        }
    }

    if (Test-Path -LiteralPath 'build/tools/freetype.dll') {
        & $exe art --out "$root/art"
        if ($LASTEXITCODE) {throw 'Art generation failed'}
        foreach ($file in 'font.bin','font_ui.bin') {
            if ((Get-FileHash "$root/art/$file").Hash -ne (Get-FileHash "assets/$file").Hash) {
                throw "Check generated $file"
            }
        }
        $icon = [Drawing.Image]::FromFile("$root/art/icon.png")
        try {
            if ($icon.Width -ne 144 -or $icon.Height -ne 80) {throw 'Unexpected icon size'}
        } finally { $icon.Dispose() }
    }

    # Small synthetic update. The label directory contains one tile followed by the sentinel.
    foreach ($file in "$game/EBOOT.PBP","$game/voice_ru.bin","$game/gps_last.bin","$root/assets/voice_en.bin",
                      "$root/assets/OFL.txt",
                      "$root/docs/LANGUAGES.txt","$root/docs/UPDATE-Vector.txt","$root/build/tools/VoicePack.exe") {
        'fixture' | Set-Content -LiteralPath $file
    }
    'NAM1' | Set-Content -LiteralPath "$atlas/tiles.nam" -NoNewline
    'VTA2' | Set-Content -LiteralPath "$atlas/tiles.bin" -NoNewline
    [byte[]]$labels = [Text.Encoding]::ASCII.GetBytes('LBL1') + [BitConverter]::GetBytes([int]4)
    foreach ($value in 1,0,28,-1,28) { $labels += [BitConverter]::GetBytes($value) }
    [IO.File]::WriteAllBytes("$atlas/tiles.lbl", $labels)
    & $exe package --only update --root $root | Out-Null
    if ($LASTEXITCODE) {throw 'Could not build update'}
    $path = "$root/releases/GPS-PSP-Vector-Update.zip"
    $zip = [IO.Compression.ZipFile]::OpenRead($path)
    try {
        $names = $zip.Entries.FullName
        if ($names.Count -ne 8 -or 'tools/VoicePack.exe' -notin $names -or
            'GPS_VEC/voice_ru.bin' -in $names -or 'GPS_VEC/gps_last.bin' -in $names) {
            throw 'Unexpected update contents'
        }
    } finally { $zip.Dispose() }
    $digest = (Get-FileHash -LiteralPath $path).Hash
    if (!((Get-Content "$root/releases/SHA256SUMS.txt") -contains "$digest  GPS-PSP-Vector-Update.zip")) {
        throw 'Unexpected update checksum'
    }
    foreach ($feature in 'Waypoints','Transfers','LastMile') {
        $feature | Set-Content -LiteralPath "$root/docs/UPDATE-$feature.txt" -NoNewline
        & $exe package --only $feature.ToLowerInvariant() --root $root | Out-Null
        if ($LASTEXITCODE) {throw "Could not build $feature update"}
        $archive = "GPS-PSP-Vector-$feature-0.21.zip"
        $zip = [IO.Compression.ZipFile]::OpenRead("$root/releases/$archive")
        try {
            $expected = @('UPDATE.txt','GPS_VEC/EBOOT.PBP','GPS_VEC/languages/en.ini','GPS_VEC/OFL.txt')
            if (Compare-Object $expected $zip.Entries.FullName -CaseSensitive) {throw "Unexpected $feature update contents"}
            $reader = [IO.StreamReader]::new($zip.GetEntry('UPDATE.txt').Open())
            try {
                if ($reader.ReadToEnd() -cne $feature) {throw "Incorrect instructions in $archive"}
            } finally { $reader.Dispose() }
        } finally { $zip.Dispose() }
        $hash = (Get-FileHash -LiteralPath "$root/releases/$archive").Hash
        if ((Get-Content "$root/releases/SHA256SUMS.txt") -notcontains "$hash  $archive") {
            throw "Unexpected checksum for $archive"
        }
    }
    'Parking' | Set-Content -LiteralPath "$root/docs/UPDATE-Parking.txt" -NoNewline
    $region="$root/International/GPS_VEC/maps/osm-example"
    New-Item -ItemType Directory -Force $region | Out-Null
    [byte[]]$map=[Text.Encoding]::ASCII.GetBytes('WLD1')+[BitConverter]::GetBytes(1)+[byte[]]::new(104)
    [BitConverter]::GetBytes(67000.0).CopyTo($map,24)
    [byte[]]$lots=[Text.Encoding]::ASCII.GetBytes('PRK1')+[BitConverter]::GetBytes(1)+$map[8..31]+[byte[]]::new(12)
    foreach($dir in $atlas,$region){
        [IO.File]::WriteAllBytes("$dir/map.bin",$map)
        [IO.File]::WriteAllBytes("$dir/parking.bin",$lots)
    }
    & $exe package --only parking --root $root | Out-Null
    if ($LASTEXITCODE) {throw 'Could not build parking update'}
    foreach($name in 'Vector','Regional'){
        $parkingZip="$root/releases/GPS-PSP-$name-Parking-0.21.zip"
        $zip=[IO.Compression.ZipFile]::OpenRead($parkingZip)
        try {
            $expected=if($name -eq 'Vector'){
                'UPDATE.txt','GPS_VEC/EBOOT.PBP','GPS_VEC/languages/en.ini','GPS_VEC/OFL.txt','GPS_VEC/links/m5/parking.bin'
            } else {'UPDATE.txt','GPS_VEC/maps/osm-example/parking.bin'}
            if(Compare-Object $expected $zip.Entries.FullName -CaseSensitive){throw "Unexpected $name parking contents"}
        } finally {$zip.Dispose()}
    }
    $previous=(Get-FileHash -LiteralPath $parkingZip).Hash
    $lots[8]=1
    [IO.File]::WriteAllBytes("$region/parking.bin",$lots)
    $errorText = & $exe package --only parking --root $root 2>&1
    if ($LASTEXITCODE -ne 1 -or "$errorText" -notmatch 'Mismatched parking' -or
        (Get-FileHash -LiteralPath $parkingZip).Hash -ne $previous) {
        throw 'Mismatched parking coordinates should not replace the previous update'
    }
    $labels[4] = 5
    [IO.File]::WriteAllBytes("$atlas/tiles.lbl", $labels)
    $errorText = & $exe package --only update --root $root 2>&1
    if ($LASTEXITCODE -ne 1 -or "$errorText" -notmatch 'Caption file' -or
        (Get-FileHash -LiteralPath $path).Hash -ne $digest) {
        throw 'Broken labels should not replace the previous update'
    }
    'GpsTools tests passed.'
} finally { Pop-Location }
