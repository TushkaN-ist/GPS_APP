#requires -Version 7.2
# Run with -Suite Local -Game Russia/GPS_VEC for a domestic smoke test.
# Use -Suite Explore -PcOnly for candidate crossings, then -Only id1,id2
# to repeat an exact selection. All input paths are relative to the project.
# -Gps simulates individual fixes at the start, map boundaries and destination.
# -Mode sets the mode for the built-in trips (1 car, 2 walking, 4 bicycle).
# -Suite Profiles repeats the two short border crossings on foot and by bicycle.
# -SkipCountries simulates an older installation without links/countries.tsv.
param(
    [string]$Game='build/international/game/GPS_VEC',
    [ValidateSet('Local','International','Explore','Profiles','Countries')][string]$Suite='International',
    [string[]]$Only=@(),
    [string]$TripsFile='',
    [string]$Toolchain='E:/msys64/mingw64',
    [string]$PspDev='G:/pspsdk_n',
    [string]$Emulator='.local/emu/PPSSPPWindows64.exe',
    [int]$TimeoutSeconds=1800,
    [ValidateSet(1,2,4)][int]$Mode=1,
    [switch]$Gps,
    [switch]$SkipCountries,
    [switch]$NoBuild,
    [switch]$PcOnly,
    [switch]$NoScreens
)
$ErrorActionPreference='Stop'
$oldPath=$env:PATH
$oldDev=$env:PSPDEV
Push-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
try {
    $base=(New-Item -ItemType Directory -Force 'build/international/test').FullName
    $work=(New-Item -ItemType Directory "$base/$([guid]::NewGuid().ToString('N'))").FullName
    $build='build/international/test/psp'
    $root=(Get-Item -LiteralPath $Game).FullName
    $dir="$work/game"
    $stick="$work/stick"
    New-Item -ItemType Directory "$work/pc","$dir/links","$dir/maps","$stick/PSP/SYSTEM"|Out-Null
    Write-Host "Reports in $work"
    # All coordinates are integer millionths of a degree. Foreign selectors
    # match any published shard. The C test resolves them identically on PSP.
    $cities=@{
        smolensk=@('osm-smolenskaya-oblast',54782000,32045000,'Смоленск')
        moscow=@('moscow',55752810,37611290,'Москва')
        orenburg=@('osm-orenburgskaya-oblast',51768000,55097000,'Оренбург')
        omsk=@('osm-omskaya-oblast',54984800,73368100,'Омск')
        kurgan=@('osm-kurganskaya-oblast',55440800,65341000,'Курган')
        tlt=@('tolyatti',53507800,49420400,'Тольятти')
        orsha=@('osm-belarus*',54508400,30417900,'Орша')
        vitebsk=@('osm-belarus*',55191000,30205000,'Витебск')
        minsk=@('osm-belarus*',53902300,27561800,'Минск')
        # A connected bicycle node. The central car pin has no bike path
        # reaching an exit within the application's 500 m recovery radius.
        minskBike=@('osm-belarus*',53899434,27573434,'Минск')
        aktobe=@('osm-kazakhstan*',50283000,57167000,'Актобе')
        petropavl=@('osm-kazakhstan*',54870000,69140000,'Петропавловск')
        astana=@('osm-kazakhstan*',51169000,71449000,'Астана')
        almaty=@('osm-kazakhstan*',43238000,76946000,'Алматы')
    }
    $pairs=if($Suite -eq 'Local'){
        'smolensk-moscow','moscow-smolensk','orenburg-tlt','tlt-orenburg'
    }elseif ($Suite -eq 'Countries') {
        'aktobe-astana','astana-aktobe','omsk-kurgan','kurgan-omsk',
        'astana-almaty','almaty-astana','omsk-almaty','almaty-omsk'
    }else{
        'smolensk-minsk','minsk-smolensk','orenburg-aktobe','aktobe-orenburg'
        if($Suite -ne 'Profiles'){ 'minsk-aktobe','aktobe-minsk','moscow-minsk','minsk-moscow' }
        if($Suite -eq 'Explore'){
            'smolensk-orsha','orsha-smolensk',
            'smolensk-vitebsk','vitebsk-smolensk','omsk-petropavl','petropavl-omsk',
            'orsha-aktobe','aktobe-orsha','minsk-petropavl','petropavl-minsk',
            'minsk-astana','astana-minsk','aktobe-astana','astana-aktobe',
            'astana-almaty','almaty-astana','minsk-almaty','almaty-minsk',
            'omsk-almaty','almaty-omsk','orenburg-almaty','almaty-orenburg'
        }
    }
    $inputRows=@(if($TripsFile){
        Get-Content -LiteralPath $TripsFile -Encoding utf8 | Where-Object {$_ -and !($_.StartsWith('#'))}
    }else{
        foreach ($id in $pairs) {
            $a,$b=$id.Split('-')
            $src=$cities[$a]; $dst=$cities[$b]
            $modes=if ($Suite -eq 'Profiles') {2,4} else {$Mode}
            foreach ($m in $modes) {
                $key=$id
                if ($Suite -eq 'Profiles') { $key+=@{2='-foot';4='-bike'}[$m] }
                if ($a -eq 'minsk' -and $m -eq 4) { $src=$cities.minskBike }
                if ($b -eq 'minsk' -and $m -eq 4) { $dst=$cities.minskBike }
                @($key,$src[0],$src[1],$src[2],$dst[0],$dst[1],$dst[2],$m,1,$dst[3]) -join ([char]9)
            }
        }
    })
    $tests=@($inputRows|Where-Object {!$Only.Count -or $_.Split([char]9)[0] -in $Only})
    $expected=@($tests|ForEach-Object {$_.Split([char]9)[0]})
    if(!$tests.Count -or ($Only.Count -and $Only.Count -ne $tests.Count) -or
       ($expected|Sort-Object -Unique).Count -ne $tests.Count) {throw 'No trips or invalid selection'}
    if(@($tests | Where-Object {$_ -notmatch '^[a-z0-9-]{1,47}\t[a-z0-9*-]{1,31}\t-?\d+\t-?\d+\t[a-z0-9*-]{1,31}\t-?\d+\t-?\d+\t[124]\t[01]\t[^\r\n\t]+$'}).Count){
        throw 'Invalid trip. Required TSV fields: id, origin, lat_e6, lon_e6, destination, lat_e6, lon_e6, mode, shots, title'
    }
    $tests | ForEach-Object {
        $fields=$_.Split([char]9)
        if ($NoScreens) { $fields[8]='0' }
        @($fields[0..8])+@([int]$Gps.IsPresent,$fields[9]) -join ([char]9)
    } | Set-Content -Encoding utf8 -LiteralPath "$dir/trips.tsv"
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
        & gcc -O2 -Wall -Wextra -Werror -std=c11 -Isrc/psp/include tests/test_international.c @src -lz -lm -o $exe
        if($LASTEXITCODE){throw 'International PC test build failed'}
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
    $countries=@{}
    if (!$SkipCountries -and (Test-Path -LiteralPath "$root/links/countries.tsv")) {
        $files["$dir/links/countries.tsv"]="$root/links/countries.tsv"
        foreach ($row in Import-Csv -Encoding utf8 -Delimiter ([char]9) -LiteralPath "$root/links/countries.tsv") {
            $countries.Add($row.network,$row.country)
        }
        if (!$countries.Count) {throw 'No networks listed in countries.tsv'}
    }
    function Read-JourneyReport([string]$Path) {
        $summary=Get-Content -LiteralPath "$Path/result.txt" -Encoding utf8
        Write-Host $summary
        $rows=@(Import-Csv -Encoding utf8 -Delimiter ([char]9) -LiteralPath "$Path/trips.tsv")
        $legs=@(Import-Csv -Encoding utf8 -Delimiter ([char]9) -LiteralPath "$Path/legs.tsv")
        $rows | Format-Table id,parts,switches,crossings,countries,travelled_dm,plan_us,max_switch_us,end_gap,status,error | Out-Host
        if(!$summary.StartsWith("maps=$($maps.Count) incomplete=0 jobs=$($tests.Count) failed=0 ") -or
           $rows.Count -ne $tests.Count -or (Compare-Object $rows.id $expected -SyncWindow 0) -or
           @($rows|Where-Object {$_.status -ne 'ok' -or [int]$_.switches -lt 1 -or [int]$_.arrived -ne 1 -or
              [int]$_.travelled_dm -le 0 -or $_.predicted_dm -ne $_.travelled_dm}).Count -or
           $legs.Count -ne $rows.Count+($rows|Measure-Object switches -Sum).Sum -or
           @($legs|Where-Object {$_.status -ne 'ok' -or [int]$_.seam_cm -gt 400 -or [int]$_.points -le 0}).Count){
            throw "Journey check failed in $Path"
        }
        if ($countries.Count) {
            foreach ($trip in $rows) {
                $from=$countries[$trip.origin]
                $to=$countries[$trip.destination]
                $seen=@($legs | Where-Object id -eq $trip.id | ForEach-Object { $countries[$_.area] })
                if (!$from -or !$to -or $seen.Count -ne [int]$trip.parts -or
                    ($from -eq $to -and @($seen | Where-Object {$_ -ne $from}).Count)) {
                    throw "Unexpected countries for $($trip.id) in $Path ($($seen -join ', '))"
                }
            }
        }
        [PSCustomObject]@{Rows=$rows;Legs=$legs}
    }
    try {
        foreach ($target in $files.Keys) {
            New-Item -ItemType HardLink -Path $target -Target $files[$target] | Out-Null
        }
        Push-Location -LiteralPath $dir
        try { & $exe } finally {Pop-Location}
        $pc=Read-JourneyReport "$work/pc"
        if($LASTEXITCODE){throw 'International PC test failed'}
        if($PcOnly){return}
        $env:PSPDEV=$PspDev
        $env:PATH="$PspDev/bin;$oldPath"
        if(!$NoBuild){
            & make -s BENCH=9
            if ($LASTEXITCODE){throw 'International PSP test build failed'}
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
        $psp=Read-JourneyReport $stick
        foreach($table in 'Rows','Legs'){
            $fields=@($pc.$table[0].PSObject.Properties.Name | Where-Object {$_ -notin 'plan_us','switch_us','max_switch_us','arena'})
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
