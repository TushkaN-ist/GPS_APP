# Windows x64. Build prerequisites: a MinGW-w64 toolchain with zlib, a
# RoutingKit checkout (same as tools/region.ps1), the .NET 9 SDK. The deployed program needs none of these.
param(
    [string]$Toolchain = 'E:/msys64/mingw64',
    [string]$RoutingKit = '.local/RoutingKit',
    [switch]$ReuseNative,
    [switch]$NoInstall
)
$ErrorActionPreference = 'Stop'
$originalPath = $env:PATH
Push-Location (Split-Path -Parent $PSScriptRoot)
try {
    $work = 'build/export_engine'
    $native = "$work/native"
    $dist = "$work/dist/map_export"
    $env:PATH = "$Toolchain/bin;$env:PATH"
    New-Item -ItemType Directory -Force $native | Out-Null
    if (!$ReuseNative) {
        # No -march=native: the resulting engine must run on other x64 PCs.
        $sources = 'contraction_hierarchy','graph_util','timer','bit_vector','vector_io' |
            ForEach-Object { "$RoutingKit/src/$_.cpp" }
        & g++ -std=c++17 -O3 -static -s -DNDEBUG -DROUTING_KIT_NO_ALIGNED_ALLOC "-I$RoutingKit/include" src/maps/native/region_ch.cpp @sources -o "$native/region_ch.exe"
        if ($LASTEXITCODE) { throw 'region_ch build failed' }
        & g++ -std=c++17 -O3 -static -s -fopenmp src/maps/native/pack_roads.cpp -lz -o "$native/pack_roads.exe"
        if ($LASTEXITCODE) { throw 'pack_roads build failed' }
        & g++ -std=c++17 -O3 -static -s src/maps/native/road_options.cpp -lz -o "$native/road_options.exe"
        if ($LASTEXITCODE) { throw 'road_options build failed' }
        & gcc -std=c11 -O3 -static -s -Isrc/psp/include src/maps/native/export_check.c src/psp/map/map.c src/psp/map/map_io.c src/psp/nav/route.c src/psp/nav/region_route.c src/psp/map/region_tiles.c src/psp/map/vector.c src/psp/ui/font.S src/psp/search/address.c -lz -lm -o "$native/export_check.exe"
        if ($LASTEXITCODE) { throw 'export_check build failed' }
        & gcc -Isrc/psp/include -std=c11 -O3 -fopenmp -c src/psp/map/vector.c -o "$work/vector.o"
        if ($LASTEXITCODE) { throw 'vector build failed' }
        & gcc -c src/psp/ui/font.S -o "$work/font.o"
        if ($LASTEXITCODE) { throw 'font build failed' }
        & g++ -std=c++17 -O3 -static -s -fopenmp src/maps/native/vector_tiles.cpp "$work/vector.o" "$work/font.o" -lz -o "$native/vector_tiles.exe"
        if ($LASTEXITCODE) { throw 'vector_tiles build failed' }
    }
    $env:PATH = $originalPath
    # Publish a self-contained win-x64 executable. Stage in an empty directory so
    # a previous payload cannot leak into a new release.
    $root = (Get-Location).Path
    $work = (Resolve-Path -LiteralPath $work).Path
    $dist = Join-Path $work 'dist/map_export'
    $stage = Join-Path $work ("stage-" + [guid]::NewGuid().ToString("N"))
    New-Item -ItemType Directory -Path $stage | Out-Null
    dotnet publish src/maps/MapExport.csproj -c Release --artifacts-path build/dotnet -o $stage
    if ($LASTEXITCODE) {throw 'Failed to publish the C# map compiler'}
    if ((Get-ChildItem -LiteralPath $stage -File | Where-Object Name -ne 'map_export.exe')) {
        throw 'Unexpected runtime sidecar. Check the single-file build before packaging.'
    }
    New-Item -ItemType Directory -Force "$stage/native/assets","$stage/licenses" | Out-Null
    foreach ($tool in 'region_ch','pack_roads','road_options','export_check','vector_tiles') {
        Copy-Item -LiteralPath "$native/$tool.exe" -Destination "$stage/native"
    }
    Copy-Item -LiteralPath assets/font.bin -Destination "$stage/native/assets"
    if (Get-ChildItem -LiteralPath "$stage/native" -Recurse -File | Where-Object Length -eq 0) {
        throw 'Empty native tool or font. Check for a concurrent build.'
    }
    Copy-Item -LiteralPath assets/OFL.txt -Destination "$stage/licenses"
    Copy-Item -Path 'src/maps/licenses/*.txt' -Destination "$stage/licenses"
    Copy-Item -LiteralPath "$RoutingKit/LICENSE" -Destination "$stage/licenses/RoutingKit.txt"
    foreach ($lib in 'gcc-libs','libwinpthread','zlib') {
        Copy-Item -LiteralPath "$Toolchain/share/licenses/$lib" -Recurse -Destination "$stage/licenses"
    }

    $assets = Get-Content -Raw -LiteralPath 'build/dotnet/obj/MapExport/project.assets.json' | ConvertFrom-Json -AsHashtable
    $package = 'Microsoft.NETCore.App.Runtime.win-x64'
    $runtime = $assets.project.frameworks['net9.0'].downloadDependencies | Where-Object name -eq $package
    $version = $runtime.version.TrimStart('[').Split(',')[0]
    $runtimeDir = $assets.packageFolders.Keys | ForEach-Object {Join-Path $_ "$package/$version"} |
        Where-Object {Test-Path -LiteralPath "$_/LICENSE.TXT"} | Select-Object -First 1
    if (!$runtimeDir) {throw 'Missing .NET runtime notices'}
    Copy-Item -LiteralPath "$runtimeDir/LICENSE.TXT" -Destination "$stage/licenses/dotnet.txt"
    Copy-Item -LiteralPath "$runtimeDir/THIRD-PARTY-NOTICES.TXT" -Destination "$stage/licenses"
    & "$stage/map_export.exe" --help
    if ($LASTEXITCODE) {throw 'Standalone startup failed'}

    # Swap only the generated engine folder, preserving the GUI, template and
    # custom languages. Keep any previous engine in build/ until the next clean.
    function Install-MapEngine([string]$source, [string]$target) {
        if ($target -notin @((Join-Path $root 'Exporter/engine'),(Join-Path $root 'build/export_engine/dist/map_export'))) {
            throw "Unexpected target: $target"
        }
        foreach ($path in $source, $target) {
            if (![IO.Path]::GetFullPath($path).StartsWith("$root\",[StringComparison]::OrdinalIgnoreCase)) {throw $path}
            for ($dir = [IO.DirectoryInfo]::new($path); $dir.FullName -ne $root; $dir = $dir.Parent) {
                if ($dir.Exists -and ($dir.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
                    throw "Linked directory: $dir"
                }
            }
        }
        $old = Join-Path $work ("previous-" + [guid]::NewGuid().ToString("N"))
        if (Test-Path -LiteralPath $target) {
            if (!(Test-Path -LiteralPath "$target/map_export.exe") -or
                (Get-ChildItem -LiteralPath $target -Recurse -Force -Attributes ReparsePoint | Select-Object -First 1)) {
                throw "Unexpected engine folder: $target"
            }
            Move-Item -LiteralPath $target -Destination $old
        }
        try {Move-Item -LiteralPath $source -Destination $target}
        catch {
            if ((Test-Path -LiteralPath $old) -and !(Test-Path -LiteralPath $target)) {
                Move-Item -LiteralPath $old -Destination $target
            }
            throw
        }
    }
    New-Item -ItemType Directory -Force "$work/dist" | Out-Null
    Install-MapEngine $stage $dist
    if (!$NoInstall) {
        New-Item -ItemType Directory -Force 'Exporter' | Out-Null
        $candidate = Join-Path $work ("install-" + [guid]::NewGuid().ToString("N"))
        Copy-Item -LiteralPath $dist -Destination $candidate -Recurse
        Install-MapEngine $candidate (Join-Path $root 'Exporter/engine')
    }
} finally {
    $env:PATH = $originalPath
    Pop-Location
}
