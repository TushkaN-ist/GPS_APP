#requires -Version 7.2
# Real Moscow car parking and walking continuations on PC and PPSSPP.
param(
    [string]$Game='Vector/GPS_VEC',
    [string]$Index='',
    [string]$Toolchain='E:/msys64/mingw64',
    [string]$PspDev='G:/pspsdk_n',
    [string]$Emulator='.local/emu/PPSSPPWindows64.exe',
    [int]$TimeoutSeconds=420,
    [switch]$NoBuild,
    [switch]$PcOnly
)
$ErrorActionPreference='Stop'
$oldPath=$env:PATH
$oldDev=$env:PSPDEV
Push-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
try {
    $base=(New-Item -ItemType Directory -Force 'build/parking/bench').FullName
    $work=(New-Item -ItemType Directory "$base/$([guid]::NewGuid().ToString('N'))").FullName
    $build='build/parking/bench/psp'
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
        & gcc -O2 -Wall -Wextra -Werror -std=c11 -Isrc/psp/include tests/test_parking.c @src -lz -lm -o $exe
        if($LASTEXITCODE){throw 'Parking PC test build failed'}
    }
    $files=@{}
    if(!$Index){$Index="$root/links/m5/parking.bin"}
    $Index=(Get-Item -LiteralPath $Index).FullName
    # Malformed test copies live only in this run's separate fixture views.
    # All actual map files, including the original PRK1 index, are read-only.
    $network=@(Get-ChildItem -LiteralPath "$root/links/m5" -File | Where-Object {
        $_.Name -in 'map.bin','tiles.bin','tiles.lbl','tiles.nam','roads1.bin','roads2.bin','roads4.bin',
            'seasons.bin','opt1.bin','opt2.bin','opt4.bin','transit.bin','scheduled.bin','schedule.bin','railtime.bin'
    })
    New-Item -ItemType Directory "$dir/maps/moscow" | Out-Null
    foreach($name in 'map.bin','name.txt','area.bin','addresses.bin'){
        $files["$dir/maps/moscow/$name"]="$root/maps/moscow/$name"
    }
    foreach($key in 'm5','missing','truncated','grid','badfee','unknown','duplicate'){
        New-Item -ItemType Directory "$dir/links/$key" | Out-Null
        foreach($file in $network){$files["$dir/links/$key/$($file.Name)"]=$file.FullName}
        if($key -eq 'm5'){continue}
        # Load the same city under a different shared-network name.
        $view=[IO.File]::ReadAllBytes("$root/maps/moscow/map.bin")
        if($view.Length -ne 112 -or [Text.Encoding]::ASCII.GetString($view,0,4) -ne 'WLD1'){throw 'Expected WLD1'}
        [Array]::Clear($view,80,32)
        [Text.Encoding]::ASCII.GetBytes($key).CopyTo($view,80)
        New-Item -ItemType Directory "$dir/fixtures/$key" | Out-Null
        [IO.File]::WriteAllBytes("$dir/fixtures/$key/map.bin",$view)
    }
    Copy-Item -LiteralPath $Index -Destination "$dir/links/m5/parking.bin"
    $data=[IO.File]::ReadAllBytes($Index)
    if($data.Length -lt 44 -or [Text.Encoding]::ASCII.GetString($data,0,4) -ne 'PRK1' -or
       $data.Length -ne 32+12*[BitConverter]::ToUInt32($data,4)){throw 'Invalid PRK1 file'}
    [IO.File]::WriteAllBytes("$dir/links/truncated/parking.bin",[byte[]]$data[0..39])
    # Keep only real unknown-price entries around VDNKh. The free/paid
    # filters must reject them, while the unrestricted filter may use them.
    $subset=[IO.MemoryStream]::new()
    try {
        $subset.Write($data,0,32)
        for($i=32;$i -lt $data.Length;$i+=12) {
            $dy=[BitConverter]::ToInt32($data,$i+4)+158773
            if($dy -gt 2000){break}
            if($dy -lt -2000 -or [BitConverter]::ToUInt32($data,$i+8) -ne 0){continue}
            $dx=[BitConverter]::ToInt32($data,$i)+379896
            if($dx*$dx+$dy*$dy -le 4000000){$subset.Write($data,$i,12)}
        }
        $bytes=$subset.ToArray()
    } finally {$subset.Dispose()}
    if($bytes.Length -eq 32){throw 'No parking with an unknown fee near VDNKh'}
    [BitConverter]::GetBytes([uint32](($bytes.Length-32)/12)).CopyTo($bytes,4)
    [IO.File]::WriteAllBytes("$dir/links/unknown/parking.bin",$bytes)
    [BitConverter]::GetBytes([double]0).CopyTo($bytes,16)
    [IO.File]::WriteAllBytes("$dir/links/grid/parking.bin",$bytes)
    [Array]::Copy($data,8,$bytes,8,24)
    if ($bytes.Length -lt 56) {throw 'Expected at least two parking records for the duplicate fixture'}
    [byte[]]$duplicate=$bytes[0..55]
    [BitConverter]::GetBytes([uint32]2).CopyTo($duplicate,4)
    [Array]::Copy($duplicate,32,$duplicate,44,12)
    [IO.File]::WriteAllBytes("$dir/links/duplicate/parking.bin",$duplicate)
    for($i=40;$i -lt $bytes.Length;$i+=12){$bytes[$i]=3}
    [IO.File]::WriteAllBytes("$dir/links/badfee/parking.bin",$bytes)
    function Read-ParkingReport([string]$Path) {
        $rows=@(Import-Csv -Encoding utf8 -Delimiter ([char]9) -LiteralPath "$Path/parking.tsv")
        $rows|Format-Table test,filter,parking,x,y,offset_m,car_dm,walk_dm,final_gap_m,plan_us,status|Out-Host
        $summary=Get-Content -LiteralPath "$Path/result.txt"
        Write-Host $summary
        if($summary -notmatch '^jobs=(\d+) failed=0 ' -or [int]$Matches[1] -ne $rows.Count -or
            @($rows|Where-Object {$_.status -ne 'ok' -or $_.arrived -ne '1'}).Count -or
            @($rows|Where-Object {$_.test -in 'any','paid','free','gps','missing','off','unknown'}).Count -ne 7){
            throw "Parking checks failed in $Path"
        }
        foreach($case in 'gps','missing','truncated','grid','badfee','duplicate','no-free','no-paid'){
            $row=$rows|Where-Object test -eq $case
            $expected=if($case -eq 'gps'){'any'}else{'off'}
            $other=$rows|Where-Object test -eq $expected
            if(!$row -or $row.car_crc -ne $other.car_crc -or $row.walk_crc -ne $other.walk_crc -or
               $row.car_dm -ne $other.car_dm -or $row.walk_dm -ne $other.walk_dm){
                throw "Route comparison failed between $case and $expected"
            }
        }
        $rows
    }
    try {
        foreach ($target in $files.Keys) {
            New-Item -ItemType HardLink -Path $target -Target $files[$target] | Out-Null
        }
        Push-Location -LiteralPath $dir
        try { & $exe } finally {Pop-Location}
        $pc=Read-ParkingReport "$work/pc"
        if($LASTEXITCODE){throw 'Parking PC test failed'}
        if($PcOnly){return}
        $env:PSPDEV=$PspDev
        $env:PATH="$PspDev/bin;$oldPath"
        if(!$NoBuild){
            & make -s -W Makefile BENCH=14
            if ($LASTEXITCODE){throw 'Parking PSP test build failed'}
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
        $psp=Read-ParkingReport $stick
        $fields=@($pc[0].PSObject.Properties.Name | Where-Object {$_ -notin 'plan_us','switch_us'})
        $diff=Compare-Object $pc $psp -Property $fields -CaseSensitive -SyncWindow 0
        if ($diff) {$diff|Format-Table|Out-Host;throw 'PC and PPSSPP disagree'}
        foreach ($frame in 'any-preview','paid-card','free-card','gps-approach','gps-walking','gps-arrival','settings-ru','settings-en') {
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
