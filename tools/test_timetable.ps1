#requires -Version 7.2
# Replay the same WLD1/MCZ2/TRN1/SCH1 routes with a fixed Moscow clock on PC and PPSSPP.
param(
    [string]$Network='Russia/GPS_VEC/links/m5',
    [string]$Schedule='',
    [string]$Moscow='Russia/GPS_VEC/maps/moscow',
    [string]$Toolchain='E:/msys64/mingw64',
    [string]$PspDev='G:/pspsdk_n',
    [string]$Emulator='.local/emu/PPSSPPWindows64.exe',
    [switch]$PcOnly,
    [switch]$RailClock,
    [switch]$Ivanteevka,
    [ValidateRange(0,30)][int]$TransferMinutes=5,
    [int]$TimeoutSeconds=300
)
$ErrorActionPreference='Stop'
$oldPath=$env:PATH
$oldDev=$env:PSPDEV
Push-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
try {
    if ($Ivanteevka) {$RailClock=$true}
    elseif ($PSBoundParameters.ContainsKey('TransferMinutes')) {throw 'Use -TransferMinutes with -Ivanteevka'}
    if (!$Schedule) {$Schedule=$Network}
    $build='build/timetable/tests/psp'
    $base=(New-Item -ItemType Directory -Force 'build/timetable/tests/runs').FullName
    $work=(New-Item -ItemType Directory "$base/$([guid]::NewGuid().ToString('N'))").FullName
    $dir="$work/game"
    $stick="$work/stick"
    $atlas="$dir/links/m5"
    $local="$dir/maps/moscow"
    New-Item -ItemType Directory "$work/pc",$atlas,$local,"$stick/PSP/SYSTEM"|Out-Null
    $files=@{}
    if ($Ivanteevka) {
        New-Item -ItemType Directory "$atlas/winter" | Out-Null
        Set-Content -LiteralPath "$dir/ivanteevka.txt" -Encoding ASCII -Value $TransferMinutes
        foreach ($name in 'roads1.bin','roads2.bin','roads4.bin','opt1.bin','opt2.bin','opt4.bin') {
            $files["$atlas/winter/$name"]="$Network/winter/$name"
        }
    }
    foreach ($name in 'map.bin','tiles.bin','tiles.lbl','tiles.nam','roads1.bin','roads2.bin','roads4.bin',
                      'opt1.bin','opt2.bin','opt4.bin','seasons.bin','transit.bin') {
        $files["$atlas/$name"]="$Network/$name"
    }
    if (Test-Path -LiteralPath "$Network/tiles.trk") {
        $files["$atlas/tiles.trk"]="$Network/tiles.trk"
    }
    foreach ($name in 'map.bin','addresses.bin') { $files["$local/$name"]="$Moscow/$name" }
    foreach ($name in 'scheduled.bin','schedule.bin') {
        $files["$atlas/$name"]="$Schedule/$name"
        Write-Host "$name SHA-256 $((Get-FileHash -LiteralPath "$Schedule/$name").Hash)"
    }
    if ($RailClock) {
        $files["$atlas/railtime.bin"]="$Schedule/railtime.bin"
        Write-Host "RLT1 SHA-256 $((Get-FileHash -LiteralPath "$Schedule/railtime.bin").Hash)"
    }
    Write-Host "Timetable reports in $work"
    try {
        foreach ($target in $files.Keys) {
            $src=(Get-Item -LiteralPath $files[$target]).FullName
            New-Item -ItemType HardLink -Path $target -Target $src | Out-Null
        }
        $env:PATH="$Toolchain/bin;$oldPath"
        $sources='src/psp/map/map.c','src/psp/map/map_io.c','src/psp/nav/route.c','src/psp/nav/region_route.c',
                 'src/psp/map/region_tiles.c','src/psp/map/vector.c','src/psp/ui/font.S',
                 'src/psp/nav/nav.c','src/psp/nav/reacquire.c','src/psp/nav/heading.c',
                 'src/psp/nav/maneuver.c','src/psp/app/lang.c'
        & gcc -std=c11 -O2 -Wall -Wextra -Werror -Isrc/psp/include tests/test_timetable.c @sources -lz -lm -o "$work/timetable.exe"
        if ($LASTEXITCODE) {throw 'PC timetable build failed'}
        Push-Location -LiteralPath $dir
        try { & "$work/timetable.exe" } finally {Pop-Location}
        function Read-TimetableReport([string]$Path) {
            $rows=@(Import-Csv -Encoding utf8 -Delimiter ([char]9) -LiteralPath "$Path/timetable.tsv")
            $legs=@(Import-Csv -Encoding utf8 -Delimiter ([char]9) -LiteralPath "$Path/timetable-legs.tsv")
            if (!$rows.Count -or !$legs.Count -or $legs.Count -ne ($rows | Measure-Object rides -Sum).Sum -or
                (Get-Content "$Path/timetable-result.txt") -ne "tests=$($rows.Count) failed=0" -or
                @($rows | Where-Object status -ne 'ok').Count) {
                $rows | Format-Table | Out-Host
                $legs | Format-Table | Out-Host
                throw "Failed timetable checks in $Path"
            }
            $details=@()
            if ($Ivanteevka) {
                $details=@(Import-Csv -Encoding utf8 -Delimiter ([char]9) -LiteralPath "$Path/profiles.tsv")
                if ($details.Count -ne $rows.Count) {throw 'Incomplete profile measurements'}
            }
            [pscustomobject]@{Rows=$rows; Legs=$legs; Details=$details}
        }
        $pc=Read-TimetableReport "$work/pc"
        $pc.Rows | Format-Table test,date,start_s,flags,journey,plan_us,retry_us,status
        $pc.Legs | Format-Table test,ride,line,from,to,depart_s,arrive_s,wait_s,walk_dm
        if ($LASTEXITCODE) {throw 'PC timetable test failed'}
        if ($PcOnly) {return}
        $env:PSPDEV=$PspDev
        $env:PATH="$PspDev/bin;$oldPath"
        & make -s BENCH=8 BUILD=$build
        if ($LASTEXITCODE) {throw 'PSP timetable build failed'}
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
                if (Test-Path "$stick/timetable-result.txt") {break}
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
        $psp=Read-TimetableReport $stick
        $psp.Rows | Format-Table test,date,start_s,flags,journey,plan_us,retry_us,status
        foreach ($table in 'Rows','Legs','Details') {
            if (!$pc.$table.Count) {continue}
            $fields=@($pc.$table[0].PSObject.Properties.Name | Where-Object {$_ -notin 'plan_us','retry_us'})
            $diff=Compare-Object $pc.$table $psp.$table -Property $fields -CaseSensitive -SyncWindow 0
            if ($diff) {$diff | Format-Table; throw "PC and PPSSPP disagree in $table"}
        }
        Write-Host "All $($pc.Rows.Count) timetable cases and $($pc.Legs.Count) rides agree on PC and PPSSPP."
    } finally {
        foreach ($target in $files.Keys) {
            if (Test-Path -LiteralPath $target) {Remove-Item -LiteralPath $target}
        }
    }
} finally {
    $env:PATH=$oldPath
    $env:PSPDEV=$oldDev
    Pop-Location
}
