#requires -Version 7.2
param(
    [string]$Game='build/road6/GPS_APP',
    [string]$Toolchain='E:/msys64/mingw64',
    [string]$PspDev='G:/pspsdk_n',
    [string]$Emulator='.local/emu/PPSSPPWindows64.exe',
    [switch]$PPSSPP,
    [int]$TimeoutSeconds=300
)
$ErrorActionPreference='Stop'
$oldPath=$env:PATH
$oldDev=$env:PSPDEV
$links=@()
Push-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
try {
    $root=(Get-Item -LiteralPath $Game).FullName
    $base=(New-Item -ItemType Directory -Force build/road6-test).FullName
    $work=(New-Item -ItemType Directory "$base/$([guid]::NewGuid().ToString('N'))").FullName
    $isolated="$work/GPS_APP"
    $stick="$work/stick"
    Write-Host "Reports in $work"
    New-Item -ItemType Directory "$isolated/maps","$isolated/links","$stick/PSP/SYSTEM" | Out-Null
    # Exclude old folders and shared atlases from the test installation.
    foreach ($region in 'samara','ulyanovsk','penza','mordovia','ryazan','moscow') {
        $stem="osm-$region.gpsmap"
        if (!(Test-Path -LiteralPath "$root/maps/$stem" -PathType Leaf)) {throw "Missing $stem"}
        foreach ($item in Get-ChildItem -LiteralPath "$root/maps" -File -Filter "$stem*") {
            if ($item.Name -notmatch '\.gpsmap(\.\d{3})?$') {continue}
            $link=New-Item -ItemType HardLink -Path "$isolated/maps/$($item.Name)" -Target $item.FullName
            $links+=$link.FullName
        }
    }
    $link=New-Item -ItemType HardLink -Path "$isolated/maps/osm-moscow.gpsdata" -Target "$root/maps/osm-moscow.gpsdata"
    $links+=$link.FullName
    # These are generated only on the private test stick.
    Set-Content -LiteralPath "$isolated/maps/osm-moscow.gpspatch" -Encoding utf8BOM -Value @(
        '20261228 20261228 train 7108'
        '20261228 20261228 bus 533'
        '20261228 20261228 metro 10'
        '20261230 20261230 metro 1'
        '20260230 20261229 train *'
    )
    Set-Content -LiteralPath "$isolated/maps/osm-samara.gpspatch" -Encoding ascii -Value @(
        '20300401 20300407 car 53.51520841 49.26718943 35'
    )
    if (Test-Path -LiteralPath "$root/links/borders.gpsmap" -PathType Leaf) {
        $link=New-Item -ItemType HardLink -Path "$isolated/links/borders.gpsmap" -Target "$root/links/borders.gpsmap"
        $links+=$link.FullName
    } elseif (!(Test-Path -LiteralPath "$root/links/borders1.bin" -PathType Leaf)) {throw 'Missing car border graph'}
    foreach ($item in Get-ChildItem -LiteralPath "$root/links" -File -Recurse -Filter 'borders*.bin') {
        $relative=[IO.Path]::GetRelativePath("$root/links",$item.FullName).Replace('\','/')
        if ($relative -notmatch '^(winter/)?(opt[1-7]/)?borders[124]\.bin$') {continue}
        $path="$isolated/links/$relative"
        New-Item -ItemType Directory -Force (Split-Path -Parent $path) | Out-Null
        $link=New-Item -ItemType HardLink -Path $path -Target $item.FullName
        $links+=$link.FullName
    }
    $src=@(
        'src/psp/app/lang.c'
        'src/psp/map/catalog.c','src/psp/map/map.c','src/psp/map/map_io.c','src/psp/map/region_tiles.c','src/psp/map/vector.c'
        'src/psp/map/view.c','src/psp/map/captions.c'
        'src/psp/nav/journey.c','src/psp/nav/borders.c','src/psp/nav/route.c','src/psp/nav/region_route.c','src/psp/nav/nav.c'
        'src/psp/nav/reacquire.c','src/psp/nav/maneuver.c','src/psp/nav/heading.c'
        'src/psp/search/street_names.c','src/psp/search/translit.c','src/psp/search/address.c','src/psp/search/search.c'
        'src/psp/ui/font_ui.S','src/psp/ui/font.S','src/psp/ui/theme.c'
    )
    $env:PATH="$Toolchain/bin;$oldPath"
    # All temporary closures stay in the scratch directory. This also
    # exercises opening a single region without any border or timetable file.
    $standalone=(New-Item -ItemType Directory "$work/standalone").FullName
    $link=New-Item -ItemType HardLink -Path "$standalone/osm-samara.gpsmap" -Target "$root/maps/osm-samara.gpsmap"
    $links+=$link.FullName
    $closures="$work/road_closures.exe"
    gcc -O2 -Wall -Wextra -Werror -std=c11 -Isrc/psp/include tests/test_road_closures.c @src -lz -lm -o $closures
    if ($LASTEXITCODE) {throw 'Could not compile road closure test'}
    Push-Location -LiteralPath $standalone
    try {
        & $closures | Tee-Object -FilePath "$work/closures.txt"
        if ($LASTEXITCODE) {throw 'Road closure test failed'}
    } finally {Pop-Location}
    $exe="$work/road6.exe"
    gcc -O2 -Wall -Wextra -Werror -std=c11 -Isrc/psp/include tests/test_road6.c @src -lz -lm -o $exe
    if ($LASTEXITCODE) {throw 'Could not compile six-region test'}
    New-Item -ItemType Directory -Path "$standalone/maps" | Out-Null
    New-Item -ItemType File -Path "$standalone/test-base-only" | Out-Null
    $link=New-Item -ItemType HardLink -Path "$standalone/maps/osm-moscow.gpsmap" -Target "$root/maps/osm-moscow.gpsmap"
    $links+=$link.FullName
    Push-Location -LiteralPath $standalone
    try {
        & $exe
        if ($LASTEXITCODE) {throw 'Standalone Moscow, missing timetable'}
        Set-Content -LiteralPath 'maps/osm-moscow.gpsdata' -Encoding ascii -Value 'truncated update'
        & $exe
        if ($LASTEXITCODE) {throw 'Standalone Moscow, damaged timetable'}
    } finally {Pop-Location}
    Push-Location -LiteralPath $isolated
    try {
        & $exe | Tee-Object -FilePath "$work/host.txt"
        if ($LASTEXITCODE) {throw 'Six-region test failed on host'}
    } finally {Pop-Location}
    if (!$PPSSPP) {return}
    $env:PSPDEV=$PspDev
    $env:PATH="$PspDev/bin;$oldPath"
    make -s BENCH=17
    if ($LASTEXITCODE) {throw 'Could not build six-region test for PSP'}
    Copy-Item -LiteralPath "$base/psp/GPS_APP/EBOOT.PBP" -Destination $isolated
    Set-Content -LiteralPath "$stick/PSP/SYSTEM/ppsspp.ini" -Encoding ASCII -Value @'
[Sound]
GameVolume = 0
[Graphics]
InternalResolution = 1
[SystemParam]
PSPModel = 0
'@
    $file=Get-Item -LiteralPath $Emulator
    $arguments=@('--windowed','--graphics=directx11','--no-save-config','--no-recent',
        "--memstick=""$stick""","--log=""$stick/ppsspp.log""",'--loglevel=4',"""$isolated/EBOOT.PBP""")
    $proc=Start-Process -FilePath $file.FullName -WorkingDirectory $file.DirectoryName -WindowStyle Hidden -ArgumentList $arguments -PassThru
    $report="$stick/road6-result.txt"
    try {
        $deadline=[DateTime]::UtcNow.AddSeconds($TimeoutSeconds)
        while (!$proc.HasExited -and [DateTime]::UtcNow -lt $deadline) {
            if ((Test-Path -LiteralPath $report) -and (Get-Content -LiteralPath $report -Tail 1) -match '^ROAD6 (OK|FAILED)$') {break}
            Start-Sleep -Milliseconds 500
        }
    } finally {
        if (!$proc.WaitForExit(1500)) {
            $null=$proc.CloseMainWindow()
            if (!$proc.WaitForExit(5000)) {Write-Warning "PPSSPP test window is still running (PID $($proc.Id))."}
        }
        $proc.Dispose()
    }
    $summary=Get-Content -LiteralPath $report
    $summary
    if ($summary[-1] -ne 'ROAD6 OK') {throw 'Six-region test failed on PPSSPP'}
    if (Compare-Object (Get-Content -LiteralPath "$work/host.txt") $summary -SyncWindow 0) {
        throw 'Different six-region results on PC and PPSSPP'
    }
    Write-Host 'Six regions matched on PC and PPSSPP.'
} finally {
    $env:PATH=$oldPath
    $env:PSPDEV=$oldDev
    foreach ($link in $links) {Remove-Item -LiteralPath $link}
    Pop-Location
}
