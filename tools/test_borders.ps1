param([string]$Game='Russia/GPS_VEC', [switch]$CheckArchives, [switch]$Winter, [switch]$Profiles)
$ErrorActionPreference='Stop'
Push-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
try {
    New-Item -ItemType Directory -Force build/tests | Out-Null
    $exe=Join-Path (Get-Location) 'build/tests/test_borders.exe'
    $src=@(
        'src/psp/app/lang.c'
        'src/psp/map/catalog.c','src/psp/map/map.c','src/psp/map/map_io.c','src/psp/map/region_tiles.c','src/psp/map/vector.c'
        'src/psp/nav/journey.c','src/psp/nav/borders.c','src/psp/nav/route.c','src/psp/nav/region_route.c','src/psp/nav/nav.c'
        'src/psp/nav/reacquire.c','src/psp/nav/maneuver.c','src/psp/nav/heading.c'
        'src/psp/search/street_names.c','src/psp/search/translit.c','src/psp/search/address.c','src/psp/search/search.c'
        'src/psp/ui/font.S'
    )
    gcc -O2 -Wall -Wextra -Werror -std=c11 -Isrc/psp/include tests/test_borders.c @src -lz -lm -o $exe
    if ($LASTEXITCODE) {throw 'Could not compile border tests'}
    $file=(Get-Item -LiteralPath "$Game/links/borders1.bin").FullName
    # Corrupt only a scratch copy of the country index.
    $scratch='build/tests/broken-border'
    New-Item -ItemType Directory -Force "$scratch/links/winter" | Out-Null
    Push-Location -LiteralPath $scratch
    try {
        $copy=Join-Path (Get-Location) 'links/borders1.bin'
        $bytes=[IO.File]::ReadAllBytes($file)
        [IO.File]::WriteAllBytes($copy,$bytes)
        [IO.File]::WriteAllBytes((Join-Path (Get-Location) 'links/winter/borders1.bin'),$bytes)
        & $exe --wrong-season
        if ($LASTEXITCODE) {throw 'Summer index accepted in winter'}
        $bytes[77]=$bytes[77] -bxor 1
        [IO.File]::WriteAllBytes($copy,$bytes)
        & $exe --invalid
        if ($LASTEXITCODE) {throw 'Damaged border directory accepted'}
        [IO.File]::WriteAllBytes($copy,$bytes[0..31])
        & $exe --invalid
        if ($LASTEXITCODE) {throw 'Truncated index accepted'}
    } finally {Pop-Location}
    Push-Location -LiteralPath $Game
    try {
        if ($Profiles) { & $exe --profiles } elseif ($Winter) { & $exe --winter } else { & $exe }
        if ($LASTEXITCODE) {throw 'Multi-region route failed'}
    } finally {Pop-Location}
    if ($CheckArchives) {
        # Exercise the published ZIP layout with just the four packs described in Borders.md.
        $base=(Resolve-Path -LiteralPath 'build/tests').Path
        $scratch=Join-Path $base ("corridor-"+[guid]::NewGuid().ToString('N'))
        $archives=@('GPS-PSP-Vector-0.21.zip','Russia/tver_oblast.zip','Russia/novgorod_oblast.zip',
                    'Russia/leningrad_oblast.zip','Russia/saint_petersburg.zip','GPS-PSP-Vector-Borders-0.21.zip')
        New-Item -ItemType Directory -Path $scratch | Out-Null
        try {
            foreach ($archive in $archives) {
                $path=(Resolve-Path -LiteralPath "releases/$archive").Path
                [IO.Compression.ZipFile]::ExtractToDirectory($path,$scratch,$true)
            }
            Push-Location -LiteralPath "$scratch/GPS_VEC"
            try {
                & $exe --corridor
                if ($LASTEXITCODE) {throw 'Partial installation failed'}
            } finally {Pop-Location}
        } finally {
            $resolved=(Resolve-Path -LiteralPath $scratch).Path
            if ((Split-Path -Parent $resolved) -eq $base -and
                (Split-Path -Leaf $resolved) -match '^corridor-[a-f0-9]{32}$') {
                Remove-Item -LiteralPath $resolved -Recurse -Force
            }
        }
    }
} finally {Pop-Location}
