# Build the Windows command-line utilities with the same SDK as the exporter UI.
param([switch]$WithFreeType)
$ErrorActionPreference = 'Stop'
Push-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
try {
    $sdk = Join-Path (Split-Path (Get-Command dotnet.exe).Source) "sdk/$(dotnet --version)/Roslyn/bincore/csc.dll"
    $fx = Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Reference Assemblies/Microsoft/Framework/.NETFramework/v4.8'
    if (!(Test-Path -LiteralPath "$fx/mscorlib.dll")) {
        $fx = "$env:WINDIR/Microsoft.NET/Framework64/v4.0.30319"
    }
    $options = @('/nologo','/noconfig','/nostdlib+','/optimize+','/deterministic+','/langversion:latest',
                 '/utf8output','/warnaserror+','/platform:x64','/target:exe')
    foreach ($assembly in 'mscorlib','System','System.Core','System.IO.Compression') {
        $options += "/reference:$fx/$assembly.dll"
    }
    New-Item -ItemType Directory -Force build/tools | Out-Null
    dotnet $sdk @options /out:build/tools/VoicePack.exe src/tools/VoicePack.cs src/tools/VoiceImport.cs
    if ($LASTEXITCODE) {throw 'Could not compile VoicePack'}
    dotnet $sdk @options "/reference:$fx/System.Drawing.dll" /out:build/tools/GpsTools.exe src/tools/Program.cs src/tools/LanguageTemplate.cs src/tools/Art.cs src/tools/Package.cs
    if ($LASTEXITCODE) {throw 'Could not compile GpsTools'}

    # Only the optional art command renders Onest. The app and release builds stay offline.
    if ($WithFreeType) {
        $work = (Resolve-Path -LiteralPath 'build/tools').Path
        $dll = Join-Path $work 'freetype.dll'
        $hash = '1B7CF9E5080AFEE38F52D8A0C65BEF79E8042030850C9B6FAE1515D55E378CF0'
        if (!(Test-Path -LiteralPath $dll)) {
            $package = 'alvorkit.freetype.native'
            $version = '2.14.3.9'
            $url = "https://api.nuget.org/v3-flatcontainer/$package/$version/$package.$version.nupkg"
            $temp = Join-Path $work ([IO.Path]::GetRandomFileName())
            try {
                Invoke-WebRequest -Uri $url -OutFile $temp
                if ((Get-FileHash -LiteralPath $temp).Hash -ne '3F8ED0D7172F100EA62A5322F65BF2D0006BA10B192B8F0C483D0B567CE11E0C') {
                    throw 'FreeType NuGet package checksum mismatch'
                }
                $zip = [IO.Compression.ZipFile]::OpenRead($temp)
                try {
                    $entry = $zip.GetEntry('runtimes/win-x64/native/freetype.dll')
                    [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $dll)
                } finally { $zip.Dispose() }
            } finally { if (Test-Path -LiteralPath $temp) { Remove-Item -LiteralPath $temp } }
        }
        if ((Get-FileHash -LiteralPath $dll).Hash -ne $hash) {throw "Unexpected FreeType DLL: $dll"}
    }
} finally {
    Pop-Location
}
