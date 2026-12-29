#requires -Version 7.2
# Ivanteyevka to VDNKh from a real M5 atlas on PC and an isolated PPSSPP stick.
param(
    [string]$Game='Vector/GPS_VEC',
    [string]$Toolchain='E:/msys64/mingw64',
    [string]$PspDev='G:/pspsdk_n',
    [string]$Emulator='.local/emu/PPSSPPWindows64.exe',
    [int]$TimeoutSeconds=180,
    [switch]$NoBuild,
    [switch]$PcOnly
)
$ErrorActionPreference='Stop'
$oldPath=$env:PATH
$oldDev=$env:PSPDEV
Push-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
try {
    $base=(New-Item -ItemType Directory -Force 'build/lastmile/bench').FullName
    $work=(New-Item -ItemType Directory "$base/$([guid]::NewGuid().ToString('N'))").FullName
    $build='build/lastmile/bench/psp'
    $root=(Get-Item -LiteralPath $Game).FullName
    $dir="$work/game"
    $stick="$work/stick"
    New-Item -ItemType Directory "$work/pc","$dir/links","$dir/maps","$stick/PSP/SYSTEM"|Out-Null
    Write-Host "Reports in $work"
    $env:PATH="$Toolchain/bin;$oldPath"
    $exe="$base/test.exe"
    if(!$NoBuild){
        $src=@(
            'src/psp/app/lang.c'
            'src/psp/map/catalog.c','src/psp/map/map.c','src/psp/map/map_io.c','src/psp/map/region_tiles.c','src/psp/map/vector.c'
            'src/psp/nav/journey.c','src/psp/nav/borders.c','src/psp/nav/route.c','src/psp/nav/region_route.c','src/psp/nav/nav.c'
            'src/psp/nav/reacquire.c','src/psp/nav/maneuver.c','src/psp/nav/heading.c'
            'src/psp/search/street_names.c','src/psp/search/translit.c','src/psp/search/address.c','src/psp/search/search.c'
            'src/psp/ui/font.S'
        )
        & gcc -O2 -Wall -Wextra -Werror -std=c11 -Isrc/psp/include tests/test_last_mile.c @src -lz -lm -o $exe
        if($LASTEXITCODE){throw 'Last mile PC test build failed'}
    }
    $files=@{}
    foreach ($subdir in 'maps/moscow','links/m5') {
        $dst=New-Item -ItemType Directory -Path "$dir/$subdir"
        foreach ($file in Get-ChildItem -LiteralPath "$root/$subdir" -File) {
            if ($file.Name -in 'map.bin','name.txt','area.bin','addresses.bin','tiles.bin','tiles.lbl','tiles.nam',
                'roads1.bin','roads2.bin','roads4.bin','opt1.bin','opt2.bin','opt4.bin','seasons.bin',
                'transit.bin','scheduled.bin','schedule.bin','railtime.bin') {
                $files["$($dst.FullName)/$($file.Name)"]=$file.FullName
            }
        }
    }
    function Read-LastMileReport([string]$Path) {
        $rows=@(Import-Csv -Encoding utf8 -Delimiter ([char]9) -LiteralPath "$Path/last-mile.tsv")
        $rows | Format-Table test,car_dm,walk_dm,total_m,car_gap_m,final_gap_m,arrived,announced,plan_us,switch_us,status | Out-Host
        if ((Get-Content -LiteralPath "$Path/result.txt") -ne 'jobs=4 failed=0' -or
            ($rows.test -join ',') -ne 'arch,gps,no-tolls,metro' -or
            @($rows|Where-Object {$_.status -ne 'ok' -or $_.arrived -ne '1' -or $_.announced -ne '1'}).Count -or
            $rows[0].walk_crc -ne $rows[1].walk_crc -or $rows[0].car_crc -ne $rows[1].car_crc) {
            throw "Last mile checks failed in $Path"
        }
        $rows
    }
    try {
        foreach ($target in $files.Keys) {
            New-Item -ItemType HardLink -Path $target -Target $files[$target] | Out-Null
        }
        Push-Location -LiteralPath $dir
        try { & $exe } finally {Pop-Location}
        $pc=Read-LastMileReport "$work/pc"
        if($LASTEXITCODE){throw 'Last mile PC test failed'}
        if($PcOnly){return}
        $env:PSPDEV=$PspDev
        $env:PATH="$PspDev/bin;$oldPath"
        if(!$NoBuild){
            & make -s -W Makefile BENCH=12
            if ($LASTEXITCODE){throw 'Last mile PSP test build failed'}
        }
        Copy-Item -LiteralPath "$build/GPS_APP/EBOOT.PBP" -Destination $dir
        Set-Content -LiteralPath "$stick/PSP/SYSTEM/ppsspp.ini" -Encoding ASCII -Value @"
[Sound]
GameVolume = 0
[Graphics]
FrameSkip = 0
AutoFrameSkip = False
InternalResolution = 1
[SystemParam]
PSPModel = 0
"@
        $file=Get-Item -LiteralPath $Emulator
        $arguments=@('--windowed','--graphics=directx11','--no-save-config','--no-recent',
            "--memstick=""$stick""",'--xres=480','--yres=272',"--log=""$stick/ppsspp.log""",
            '--loglevel=4',"""$dir/EBOOT.PBP""")
        $proc=Start-Process -FilePath $file.FullName -WorkingDirectory $file.DirectoryName -WindowStyle Hidden -ArgumentList $arguments -PassThru
        try {
            $deadline=[DateTime]::UtcNow.AddSeconds($TimeoutSeconds)
            while (!$proc.HasExited -and [DateTime]::UtcNow -lt $deadline) {
                if (Test-Path "$stick/result.txt") {break}
                Start-Sleep -Milliseconds 500
            }
        } finally {
            if (!$proc.WaitForExit(1500)) {
                $null=$proc.CloseMainWindow()
                if (!$proc.WaitForExit(5000)) {Write-Warning "PPSSPP test window is still running (PID $($proc.Id))."}
            }
            $proc.Dispose()
        }
        Add-Type -AssemblyName System.Drawing
        foreach ($raw in Get-ChildItem -LiteralPath $stick -File -Filter '*.bgr') {
            $pixels=[IO.File]::ReadAllBytes($raw.FullName)
            if ($pixels.Length -ne 480*272*4) {throw "Invalid framebuffer $raw"}
            $format=[Drawing.Imaging.PixelFormat]::Format32bppRgb
            $image=[Drawing.Bitmap]::new(480,272,$format)
            try {
                $data=$image.LockBits([Drawing.Rectangle]::new(0,0,480,272),[Drawing.Imaging.ImageLockMode]::WriteOnly,$format)
                try { [Runtime.InteropServices.Marshal]::Copy($pixels,0,$data.Scan0,$pixels.Length) }
                finally { $image.UnlockBits($data) }
                $image.Save("$work/$($raw.BaseName).png",[Drawing.Imaging.ImageFormat]::Png)
            } finally { $image.Dispose() }
        }
        $psp=Read-LastMileReport $stick
        $fields=@($pc[0].PSObject.Properties.Name | Where-Object {$_ -notin 'plan_us','switch_us'})
        $diff=Compare-Object $pc $psp -Property $fields -CaseSensitive -SyncWindow 0
        if ($diff) {$diff|Format-Table|Out-Host;throw 'PC and PPSSPP disagree'}
        foreach ($frame in '01-preview','02-approach','03-walking','04-arrival','05-split','06-english') {
            if (!(Test-Path -LiteralPath "$work/$frame.png")) {throw "Missing frame $frame"}
        }
        Write-Host "PC and PPSSPP agree on $($pc.Count) trips. Reports and frames in $work"
    } finally {
        foreach ($target in $files.Keys) {
            if(Test-Path -LiteralPath $target){Remove-Item -LiteralPath $target}
        }
    }
} finally {
    $env:PATH=$oldPath
    $env:PSPDEV=$oldDev
    Pop-Location
}
