# Windows 10/11, .NET SDK 9, system .NET Framework 4.8. No NuGet packages.
param([switch]$Test, [string]$Pbf, [string]$Output)
$ErrorActionPreference='Stop'
# Resolve user-supplied paths relative to the caller, even outside the checkout.
if ($Pbf -and $Output) {
    $source=(Resolve-Path -LiteralPath $Pbf).Path
    $destination=$ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Output)
}
$root=(Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '../..')).Path
Push-Location -LiteralPath $root
try {
    $sdk = Join-Path (Split-Path (Get-Command dotnet.exe).Source) "sdk/$(dotnet --version)/Roslyn/bincore/csc.dll"
    $fx = Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Reference Assemblies/Microsoft/Framework/.NETFramework/v4.8'
    if (!(Test-Path -LiteralPath "$fx/mscorlib.dll")) {
        $fx = "$env:WINDIR/Microsoft.NET/Framework64/v4.0.30319"
    }
    New-Item -ItemType Directory -Force 'build/exporter_ui','Exporter/languages' | Out-Null
    $work=(Resolve-Path -LiteralPath 'build/exporter_ui').Path
    $options = @('/nologo','/noconfig','/nostdlib+','/optimize+','/deterministic+','/langversion:latest','/utf8output','/warnaserror+','/platform:x64','/win32manifest:src/exporter/app.manifest')
    foreach ($assembly in 'mscorlib','System','System.Core','System.Windows.Forms','System.Drawing','System.Web.Extensions','System.Net.Http') {
        $options+="/reference:$fx/$assembly.dll"
    }
    $sources=(Get-ChildItem 'src/exporter/*.cs' -Exclude '*Tests.cs','IconBuilder.cs').FullName
    # Compile a helper to generate the multi-resolution .ico from
    # the same vector artwork as the window header. No graphic tools required.
    dotnet $sdk @options /target:exe "/out:$work/IconBuilder.exe" src/exporter/Art.cs src/exporter/IconBuilder.cs
    if ($LASTEXITCODE) {throw 'Icon builder compilation failed'}
    & "$work/IconBuilder.exe" "$work/MapExporter.ico"
    if ($LASTEXITCODE) {throw 'Could not generate the application icon'}
    $languages = '/resource:src/exporter/ru.ini,Exporter.ru.ini','/resource:src/exporter/en.ini,Exporter.en.ini'
    dotnet $sdk @options @languages /resource:src/exporter/regions.tsv,Exporter.regions.tsv /target:winexe /main:Exporter.Program "/win32icon:$work/MapExporter.ico" "/out:$work/MapExporter.exe" @sources
    if ($LASTEXITCODE) {throw 'MapExporter.exe compilation failed'}
    if ($Test -or ($Pbf -and $Output)) {
        $tests=(Get-ChildItem 'src/exporter/*Tests.cs').FullName
        dotnet $sdk @options /target:exe "/win32icon:$work/MapExporter.ico" "/reference:$work/MapExporter.exe" "/out:$work/UITests.exe" @tests
        if ($LASTEXITCODE) {throw 'Test runner compilation failed'}
    }
    if ($Test) {
        & "$work/UITests.exe" screenshots $work
        if ($LASTEXITCODE) {throw 'Window smoke test failed'}
    }
    if ($Pbf -and $Output) {
        $appDir=(Resolve-Path -LiteralPath 'Exporter').Path
        Set-Content -LiteralPath "$work/broken.osm.pbf" -Encoding ASCII -Value "Invalid test data"
        & "$work/UITests.exe" fail $appDir "$work/broken.osm.pbf" "$work/broken"
        if ($LASTEXITCODE) {throw 'Expected error handling test failed'}
        & "$work/UITests.exe" cancel $appDir $source $destination
        if ($LASTEXITCODE) {throw 'Cancellation test failed'}
        & "$work/UITests.exe" export $appDir $source $destination
        if ($LASTEXITCODE) {throw 'End-to-end export failed'}
    }
    # Publish only the files owned by this build, preserving user languages,
    # the conversion engine and the GPS_VEC template.
    Copy-Item -LiteralPath "$work/MapExporter.exe" -Destination 'Exporter/MapExporter.exe' -Force
    Copy-Item -LiteralPath 'src/exporter/en.ini' -Destination 'Exporter/languages/en.ini' -Force
    Copy-Item -LiteralPath 'src/exporter/README.txt' -Destination 'Exporter/README.txt' -Force
} finally {Pop-Location}
