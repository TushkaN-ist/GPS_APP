#requires -Version 7.2
# Replay the same PBF-derived WLD1/MCZ2/TRN1 journeys on PC and PPSSPP.
param(
    [string]$Network='Russia/GPS_VEC/links/m5',
    [string]$Transit='',
    [string]$Toolchain='E:/msys64/mingw64',
    [string]$PspDev='G:/pspsdk_n',
    [string]$Emulator='.local/emu/PPSSPPWindows64.exe',
    [switch]$PcOnly,
    [int]$TimeoutSeconds=300
)
$ErrorActionPreference='Stop'
$oldPath=$env:PATH
$oldDev=$env:PSPDEV
Push-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
try {
    $build='build/surface/tests/psp'
    $base=(New-Item -ItemType Directory -Force 'build/surface/tests/runs').FullName
    $work=(New-Item -ItemType Directory "$base/$([guid]::NewGuid().ToString('N'))").FullName
    $dir="$work/game"
    $stick="$work/stick"
    New-Item -ItemType Directory "$work/pc",$dir,"$stick/PSP/SYSTEM"|Out-Null
    $files='map.bin','roads1.bin','roads2.bin','roads4.bin','opt1.bin','opt2.bin','opt4.bin','seasons.bin','transit.bin'
    if (!$Transit) {$Transit="$Network/transit.bin"}
    Write-Host "Transit SHA-256 $((Get-FileHash -LiteralPath $Transit).Hash)"
    Write-Host "Surface reports in $work"
    try {
        foreach ($name in $files) {
            $source=if ($name -eq 'transit.bin') {$Transit} else {"$Network/$name"}
            $src=(Get-Item -LiteralPath $source).FullName
            New-Item -ItemType HardLink -Path "$dir/$name" -Target $src | Out-Null
        }
        $env:PATH="$Toolchain/bin;$oldPath"
        $sources='src/psp/map/map.c','src/psp/map/map_io.c','src/psp/nav/route.c','src/psp/nav/region_route.c',
                 'src/psp/map/region_tiles.c','src/psp/map/vector.c','src/psp/ui/font.S',
                 'src/psp/nav/nav.c','src/psp/nav/reacquire.c','src/psp/nav/heading.c',
                 'src/psp/nav/maneuver.c','src/psp/app/lang.c'
        & gcc -std=c11 -O2 -Wall -Wextra -Werror -Isrc/psp/include tests/test_surface.c @sources -lz -lm -o "$work/surface.exe"
        if ($LASTEXITCODE) {throw 'PC surface build failed'}
        Push-Location -LiteralPath $dir
        try { & "$work/surface.exe" } finally {Pop-Location}
        function Read-SurfaceReport([string]$Path) {
            $rows=@(Import-Csv -Encoding utf8 -Delimiter ([char]9) -LiteralPath "$Path/surface.tsv")
            $legs=@(Import-Csv -Encoding utf8 -Delimiter ([char]9) -LiteralPath "$Path/surface-legs.tsv")
            if (!$rows.Count -or !$legs.Count -or $legs.Count -ne ($rows | Measure-Object rides -Sum).Sum -or
                (Get-Content "$Path/surface-result.txt") -ne "tests=$($rows.Count) failed=0" -or
                @($rows | Where-Object status -ne 'ok').Count) {
                $rows | Format-Table | Out-Host
                $legs | Format-Table | Out-Host
                throw "Failed surface checks in $Path"
            }
            [pscustomobject]@{Rows=$rows; Legs=$legs}
        }
        $pc=Read-SurfaceReport "$work/pc"
        $pc.Rows | Format-Table test,mode,flags,active,dm,cost,rides,demo,gps,status
        $pc.Legs | Format-Table test,ride,type,line,from,to,first,last
        if ($LASTEXITCODE) {throw 'PC surface test failed'}
        if ($PcOnly) {return}
        $env:PSPDEV=$PspDev
        $env:PATH="$PspDev/bin;$oldPath"
        & make -s BENCH=7 BUILD=$build
        if ($LASTEXITCODE) {throw 'PSP surface build failed'}
        Copy-Item -LiteralPath "$build/GPS_APP/EBOOT.PBP" -Destination $dir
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
        $file=Get-Item -LiteralPath $Emulator
        $arguments=@('--windowed','--graphics=directx11','--no-save-config','--no-recent',
            "--memstick=""$stick""",'--xres=480','--yres=272',"--log=""$stick/ppsspp.log""",
            '--loglevel=4',"""$dir/EBOOT.PBP""")
        $proc=Start-Process -FilePath $file.FullName -WorkingDirectory $file.DirectoryName -WindowStyle Hidden -ArgumentList $arguments -PassThru
        try {
            $deadline=[DateTime]::UtcNow.AddSeconds($TimeoutSeconds)
            while (!$proc.HasExited -and [DateTime]::UtcNow -lt $deadline) {
                if (Test-Path "$stick/surface-result.txt") {break}
                Start-Sleep -Milliseconds 500
            }
        } finally {
            if (!$proc.WaitForExit(1500)) {$proc.Kill(); $proc.WaitForExit()}
            $proc.Dispose()
        }
        $psp=Read-SurfaceReport $stick
        foreach ($table in 'Rows','Legs') {
            $fields=@($pc.$table[0].PSObject.Properties.Name | Where-Object {$_ -ne 'plan_us'})
            $diff=Compare-Object $pc.$table $psp.$table -Property $fields -CaseSensitive -SyncWindow 0
            if ($diff) {$diff | Format-Table; throw "PC and PPSSPP disagree in $table"}
        }
        Write-Host "All $($pc.Rows.Count) surface cases and $($pc.Legs.Count) rides agree on PC and PPSSPP."
    } finally {
        foreach ($name in $files) {
            if (Test-Path -LiteralPath "$dir/$name") {Remove-Item -LiteralPath "$dir/$name"}
        }
    }
} finally {
    $env:PATH=$oldPath
    $env:PSPDEV=$oldDev
    Pop-Location
}
