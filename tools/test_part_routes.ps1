param([string]$Engine='Exporter/engine/map_export.exe',
      [string]$Toolchain='E:/msys64/mingw64',
      [string]$PspDev='G:/pspsdk_n',
      [string]$Emulator='.local/emu/PPSSPPWindows64.exe',
      [switch]$PPSSPP)
$ErrorActionPreference='Stop'
$oldPath=$env:PATH
$oldDev=$env:PSPDEV
Push-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
try {
    dotnet build tests/maps/MapTests.csproj -c Release --artifacts-path build/dotnet
    if ($LASTEXITCODE) {throw 'Failed to build map tests'}
    $work=Join-Path (Get-Location) ('build/tests/parts-'+[guid]::NewGuid().ToString('N'))
    & build/dotnet/bin/MapTests/release_win-x64/MapTests.exe --split-export $Engine $work
    if ($LASTEXITCODE) {throw 'Could not create split maps'}
    $exe="$work/part_routes.exe"
    $src=@(
        'src/psp/app/lang.c'
        'src/psp/map/catalog.c','src/psp/map/map.c','src/psp/map/map_io.c','src/psp/map/region_tiles.c','src/psp/map/vector.c'
        'src/psp/nav/journey.c','src/psp/nav/borders.c','src/psp/nav/route.c','src/psp/nav/region_route.c','src/psp/nav/nav.c'
        'src/psp/nav/reacquire.c','src/psp/nav/maneuver.c','src/psp/nav/heading.c'
        'src/psp/search/street_names.c','src/psp/search/translit.c','src/psp/search/address.c','src/psp/search/search.c'
        'src/psp/ui/font.S'
    )
    $env:PATH="$Toolchain/bin;$oldPath"
    gcc -O2 -Wall -Wextra -Werror -std=c11 -Isrc/psp/include tests/test_part_routes.c @src -lz -lm -o $exe
    if ($LASTEXITCODE) {throw 'Could not build route test'}
    Push-Location -LiteralPath "$work/GPS_VEC"
    try {
        & $exe
        if ($LASTEXITCODE) {throw 'Could not cross the exported boundary'}
    } finally {Pop-Location}
    if (!$PPSSPP) { return }
    $env:PSPDEV=$PspDev
    $env:PATH="$PspDev/bin;$oldPath"
    make -s BENCH=15
    if ($LASTEXITCODE) {throw 'Failed to build PSP route test'}
    $stick="$work/stick"
    $eboot="$work/GPS_VEC/EBOOT.PBP"
    Copy-Item -LiteralPath 'build/parts/psp/GPS_APP/EBOOT.PBP' -Destination $eboot -Force
    New-Item -ItemType Directory -Path "$stick/PSP/SYSTEM" -Force | Out-Null
    Set-Content -LiteralPath "$stick/PSP/SYSTEM/ppsspp.ini" -Encoding ASCII -Value @'
[Sound]
GameVolume = 0
[SystemParam]
PSPModel = 0
'@
    $file=Get-Item -LiteralPath $Emulator
    $arguments=@('--windowed','--graphics=directx11','--no-save-config','--no-recent',
        "--memstick=""$stick""","--log=""$stick/ppsspp.log""",'--loglevel=4',"""$eboot""")
    $proc=Start-Process -FilePath $file.FullName -WorkingDirectory $file.DirectoryName -WindowStyle Hidden -ArgumentList $arguments -PassThru
    try {
        $deadline=[DateTime]::UtcNow.AddSeconds(240)
        while (!$proc.HasExited -and [DateTime]::UtcNow -lt $deadline) {
            if (Test-Path -LiteralPath "$stick/parts-result.txt") {break}
            Start-Sleep -Milliseconds 500
        }
    } finally {
        if (!$proc.WaitForExit(1500)) {$proc.Kill(); $proc.WaitForExit()}
        $proc.Dispose()
    }
    if ((Get-Content -LiteralPath "$stick/parts-result.txt") -ne 'routes=192') {
        throw "Failed to verify routes in $stick"
    }
    Write-Host "192 routes matched on PC and PPSSPP."
} finally {
    $env:PATH=$oldPath
    $env:PSPDEV=$oldDev
    Pop-Location
}
