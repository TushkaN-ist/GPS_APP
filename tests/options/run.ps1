#requires -Version 7.2
# Run from anywhere. By default compile the current OPT1 generator and the
# PSP reader from source. Pass -OptionsExe to test a specific build.
param(
    [string]$Toolchain = 'E:/msys64/mingw64',
    [string]$Native = 'Exporter/engine/native',
    [string]$OptionsExe,
    [string]$Work = 'build/test-options'
)
$ErrorActionPreference = 'Stop'
$oldPath = $env:PATH
$oldThreads = $env:OMP_NUM_THREADS
Push-Location -LiteralPath (Split-Path -Parent (Split-Path -Parent $PSScriptRoot))
try {
    $env:PATH = "$Toolchain/bin;$oldPath"
    $env:OMP_NUM_THREADS = '1'
    $Native = (Get-Item -LiteralPath $Native).FullName
    $Work = [IO.Directory]::CreateDirectory([IO.Path]::GetFullPath($Work,(Get-Location).Path)).FullName
    if (Test-Path -LiteralPath "$Work/map.bin") {throw 'Use a separate test directory, outside installed maps'}
    if (!$OptionsExe) {
        $OptionsExe = "$Work/road_options.exe"
        & g++ -std=c++17 -O2 -static src/maps/native/road_options.cpp -lz -o $OptionsExe
        if ($LASTEXITCODE) {throw 'Failed to build road_options'}
    }
    $OptionsExe = (Get-Item -LiteralPath $OptionsExe).FullName
    $objects = foreach ($source in 'map/map.c','map/map_io.c','nav/route.c','nav/region_route.c','map/region_tiles.c','map/vector.c','ui/font.S') {
        $obj = Join-Path $Work ([IO.Path]::GetFileNameWithoutExtension($source)+'.o')
        & gcc -std=c11 -O2 -Isrc/psp/include -c "src/psp/$source" -o $obj
        if ($LASTEXITCODE) {throw "Failed to compile $source"}
        $obj
    }
    & g++ -std=c++17 -O2 -static -isystem src/psp/include tests/options/compare.cpp @objects -lz -lm -o "$Work/compare.exe"
    if ($LASTEXITCODE) {throw 'Failed to build Dijkstra comparison'}
    foreach ($case in 'small','dense') {
        $extra = @()
        if ($case -eq 'dense') {$extra = @('--dense')}
        $dir = [IO.Directory]::CreateDirectory("$Work/$case").FullName
        if (Test-Path -LiteralPath "$dir/map.bin") {throw 'Use a separate test directory, outside installed maps'}
        Push-Location -LiteralPath $dir
        try {
            Write-Output "Fixture: $case"
            & "$Work/compare.exe" --generate @extra
            if ($LASTEXITCODE) {throw 'Failed to create graph'}
            foreach ($mode in 1,2,4) {
                & "$Native/region_ch.exe" --wide raw.bin $mode profile.raw
                if ($LASTEXITCODE) {throw "Failed to contract profile $mode"}
                & "$Native/pack_roads.exe" profile.raw "roads$mode.bin"
                if ($LASTEXITCODE) {throw "Failed to pack profile $mode"}
                & $OptionsExe "roads$mode.bin" tags.raw "opt$mode.bin" raw.bin
                if ($LASTEXITCODE) {throw "Failed to prepare options profile $mode"}
            }
            & "$Work/compare.exe" @extra
            if ($LASTEXITCODE) {throw 'Routing diverges from Dijkstra'}
        } finally {Pop-Location}
    }
} finally {
    $env:PATH = $oldPath
    $env:OMP_NUM_THREADS = $oldThreads
    Pop-Location
}
