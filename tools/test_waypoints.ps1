#requires -Version 7.2
# End-to-end waypoint routing on the PC and a private PSP-1000 Memory Stick.
# Use -Only local,west,east to select cases. -PcOnly skips the emulator.
param(
    [string]$Game='International/GPS_VEC',
    [string[]]$Only=@(),
    [string]$Toolchain='E:/msys64/mingw64',
    [string]$PspDev='G:/pspsdk_n',
    [string]$Emulator='.local/emu/PPSSPPWindows64.exe',
    [int]$TimeoutSeconds=1800,
    [switch]$NoBuild,
    [switch]$PcOnly,
    [switch]$NoScreens
)
$ErrorActionPreference='Stop'
$oldPath=$env:PATH
$oldDev=$env:PSPDEV
Push-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
try {
    $base=(New-Item -ItemType Directory -Force 'build/waypoints/test').FullName
    $work=(New-Item -ItemType Directory "$base/$([guid]::NewGuid().ToString('N'))").FullName
    $build='build/waypoints/test/psp'
    $root=(Get-Item -LiteralPath $Game).FullName
    $dir="$work/game"
    $stick="$work/stick"
    New-Item -ItemType Directory "$work/pc","$dir/links","$dir/maps","$stick/PSP/SYSTEM"|Out-Null
    Write-Host "Reports in $work"
    # Start, intermediate stops in travel order, final destination.
    $cases=[ordered]@{
        m5='demo tolyatti penza ryazan moscow'
        local='demo minsk orsha vitebsk'
        localgps='gps vitebsk orsha minsk'
        west='demo moscow smolensk minsk'
        westback='gps minsk smolensk moscow'
        east='demo orenburg aktobe astana'
        eastback='gps astana aktobe orenburg'
        south='gps orenburg aktobe almaty'
        southback='demo almaty aktobe orenburg'
        multiple='demo moscow smolensk orsha minsk'
        multipleback='gps minsk orsha smolensk moscow'
        excursion='demo minsk smolensk vitebsk'
        moving='rolling orenburg aktobe almaty'
        gap='demo vitebsk minsk gap'
        replace='edit moscow smolensk minsk'
        replacegps='editgps orenburg aktobe astana'
        full='gps minsk orsha vitebsk smolensk moscow tolyatti orenburg aktobe astana almaty'
    }
    $expected=@($cases.Keys | Where-Object {!$Only.Count -or $_ -in $Only})
    if (!$expected.Count -or ($Only.Count -and $Only.Count -ne $expected.Count)) {throw 'Invalid waypoint test selection'}
    $expected | ForEach-Object {"$_ $([int](!$NoScreens)) $($cases[$_])"} |
        Set-Content -Encoding ascii -LiteralPath "$dir/cases.txt"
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
        & gcc -O2 -Wall -Wextra -Werror -std=c11 -Isrc/psp/include tests/test_waypoints.c @src -lz -lm -o $exe
        if($LASTEXITCODE){throw 'Waypoint PC test build failed'}
    }
    $maps=@(Get-ChildItem -LiteralPath "$root/maps" -Directory | Where-Object {!$_.Name.StartsWith('.') -and (Test-Path -LiteralPath "$($_.FullName)/map.bin")})
    $links=@(Get-ChildItem -LiteralPath "$root/links" -Directory | Where-Object {!$_.Name.StartsWith('.') -and (Test-Path -LiteralPath "$($_.FullName)/map.bin")})
    if(!$maps.Count){throw "No maps in $root"}
    $files=@{}
    foreach($folder in $maps+$links){
        $dst=New-Item -ItemType Directory -Path "$dir/$($folder.Parent.Name)/$($folder.Name)"
        foreach($file in Get-ChildItem -LiteralPath $folder.FullName -File){
            if ($file.Name -in 'map.bin','name.txt','area.bin','addresses.bin','tiles.bin','tiles.lbl','tiles.nam',
                'roads1.bin','roads2.bin','roads4.bin','opt1.bin','opt2.bin','opt4.bin','seasons.bin'){
                $files["$($dst.FullName)/$($file.Name)"]=$file.FullName
            }
        }
    }
    foreach($name in 'borders1.bin','borders2.bin','borders4.bin'){
        $file="$root/links/$name"
        if(Test-Path -LiteralPath $file){$files["$dir/links/$name"]=$file}
    }
    if(Test-Path -LiteralPath "$root/links/countries.tsv"){$files["$dir/links/countries.tsv"]="$root/links/countries.tsv"}
    function Read-WaypointReport([string]$Path) {
        $summary=Get-Content -LiteralPath "$Path/result.txt" -Encoding utf8
        Write-Host $summary
        $rows=@(Import-Csv -Encoding utf8 -Delimiter ([char]9) -LiteralPath "$Path/trips.tsv")
        $legs=@(Import-Csv -Encoding utf8 -Delimiter ([char]9) -LiteralPath "$Path/legs.tsv")
        $rows | Format-Table id,driver,stops,visited,switches,legs,travelled_dm,plan_us,max_next_us,end_gap,status,error | Out-Host
        if (!$summary.StartsWith("maps=$($maps.Count) incomplete=0 jobs=$($expected.Count) failed=0 ") -or
            $rows.Count -ne $expected.Count -or (Compare-Object $rows.id $expected -SyncWindow 0) -or
            @($rows|Where-Object {$_.status -ne 'ok' -or [int]$_.stops -lt 1 -or [int]$_.arrived -ne 1 -or
                $_.stops -ne $_.visited -or [int]$_.travelled_dm -le 0}).Count -or
            $legs.Count -ne ($rows|Measure-Object legs -Sum).Sum -or
            @($legs|Where-Object {$_.status -ne 'ok' -or [int]$_.points -le 0}).Count) {
            throw "Waypoint checks failed in $Path"
        }
        [PSCustomObject]@{Rows=$rows;Legs=$legs}
    }
    try {
        foreach ($target in $files.Keys) {
            New-Item -ItemType HardLink -Path $target -Target $files[$target] | Out-Null
        }
        Push-Location -LiteralPath $dir
        try { & $exe } finally {Pop-Location}
        $pc=Read-WaypointReport "$work/pc"
        if($LASTEXITCODE){throw 'Waypoint PC test failed'}
        if($PcOnly){return}
        $env:PSPDEV=$PspDev
        $env:PATH="$PspDev/bin;$oldPath"
        if(!$NoBuild){
            # Retest both inline implementations even on SDK Make with one-second timestamps.
            & make -s -W src/psp/nav/waypoints.inc -W src/psp/app/waypoint_editor.inc BENCH=10
            if ($LASTEXITCODE){throw 'Waypoint PSP test build failed'}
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
        $psp=Read-WaypointReport $stick
        foreach($table in 'Rows','Legs'){
            $fields=@($pc.$table[0].PSObject.Properties.Name | Where-Object {$_ -notin 'plan_us','next_us','max_next_us','arena'})
            $diff=Compare-Object $pc.$table $psp.$table -Property $fields -CaseSensitive -SyncWindow 0
            if($diff){$diff|Format-Table|Out-Host;throw "PC and PPSSPP disagree in $table"}
        }
        Write-Host "PC and PPSSPP agree on $($pc.Rows.Count) trips and $($pc.Legs.Count) legs. Reports and frames in $work"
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
