param([string]$Emulator='.local/emu/PPSSPPWindows64.exe',
      [string]$Raster='build/m5/data/links/m5/tiles.bin',
      [string]$PspDev=$env:PSPDEV,[switch]$NoBuild)
$ErrorActionPreference='Stop'
Push-Location (Split-Path -Parent $PSScriptRoot)
try {
    if (!$NoBuild) { & "$PSScriptRoot/build_vector.ps1" -Stage Bench -PspDev $PspDev }
    $work=Join-Path (Get-Location) 'build/bench-vector'
    $stick="$work/stick"
    New-Item -ItemType Directory -Force "$stick/PSP/SYSTEM" | Out-Null
    # Keep tests independent of all personal emulator settings and saves.
    Set-Content -LiteralPath "$stick/PSP/SYSTEM/ppsspp.ini" -Encoding ASCII -Value @'
[Sound]
GameVolume = 0
[Graphics]
FrameSkip = 0
AutoFrameSkip = False
InternalResolution = 1
[SystemParam]
PSPModel = 0
'@
    $result="$stick/vector-bench.csv"
    if (Test-Path -LiteralPath $result) {Remove-Item -LiteralPath $result}
    $packs=@{vector='Vector/GPS_VEC'}
    if (Test-Path -LiteralPath $Raster -PathType Leaf) {
        $packs.raster=$packs.vector
    } elseif (Test-Path -LiteralPath "$work/GPS_APP/raster/map.bin") {
        Remove-Item -LiteralPath "$work/GPS_APP/raster/map.bin"
    }
    $expected=5*$packs.Count
    foreach($kind in $packs.Keys) {
        $dest="$work/GPS_APP/$kind"
        New-Item -ItemType Directory -Force $dest | Out-Null
        foreach($file in 'map.bin','tiles.bin','roads1.bin','roads2.bin','roads4.bin') {
            $source=if ($kind -eq 'raster' -and $file -eq 'tiles.bin') {
                Resolve-Path -LiteralPath $Raster
            } else {Resolve-Path "$($packs[$kind])/links/m5/$file"}
            if (Test-Path -LiteralPath "$dest/$file") { Remove-Item -LiteralPath "$dest/$file" }
            New-Item -ItemType HardLink -Path "$dest/$file" -Target $source.Path | Out-Null
        }
        if ($kind -eq 'vector') {
            Copy-Item -LiteralPath "$($packs[$kind])/links/m5/tiles.lbl","$($packs[$kind])/links/m5/tiles.nam","$($packs[$kind])/maps/moscow/addresses.bin" -Destination $dest -Force
        }
    }
    $exe=Get-Item -LiteralPath $Emulator
    $argsList=@('--windowed','--graphics=directx11','--no-save-config','--no-recent',
        "--memstick=""$stick""",'--xres=480','--yres=272',"--log=""$work/ppsspp.log""",
        '--loglevel=4',"""$work/GPS_APP/EBOOT.PBP""")
    $p=Start-Process -FilePath $exe.FullName -WorkingDirectory $exe.DirectoryName -WindowStyle Hidden -ArgumentList $argsList -PassThru
    try {
        $deadline=[DateTime]::UtcNow.AddSeconds(150)
        do {
            Start-Sleep -Milliseconds 500
            if (Test-Path -LiteralPath $result) {
                $rows=Get-Content -LiteralPath $result
                if ($rows.Count -gt $expected -or $rows[-1] -like 'error,*') {break}
            }
        } while (!$p.HasExited -and [DateTime]::UtcNow -lt $deadline)
        if (!(Test-Path $result)) {throw "PPSSPP produced no CSV, see $work/ppsspp.log"}
        $search=Import-Csv -Encoding utf8 -LiteralPath "$stick/vector-search.csv"
        if ($search.Count -ne 12 -or [int]$search[5].results -lt 1 -or [int]$search[11].results -lt 1) {throw 'Address search failed'}
        Get-Content -Encoding utf8 -LiteralPath "$stick/vector-search.csv"
        Get-Content -LiteralPath $result
        $data=Import-Csv -LiteralPath $result
        if ($data.Count -ne $expected -or $data[-1].atlas -eq 'error') {throw 'Incomplete benchmark'}
        $data | Select-Object atlas,scene,@{n='FPS';e={[math]::Round([double]$_.frames * 1000000 / [double]$_.elapsed_us,2)}},median_us,p95_us,cold_us | Format-Table
    } finally {
        if (!$p.WaitForExit(1500)) { $p.Kill() }
    }
} finally { Pop-Location }
