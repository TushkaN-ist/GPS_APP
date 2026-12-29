# Both targets run the same fixtures, with a scratch game folder on the maps' volume.
# ./tools/test_ferries.ps1
# ./tools/test_ferries.ps1 -Psp -PspDev G:/pspsdk_n
# ./tools/test_ferries.ps1 -Cases aldan,magadan,bestyakh
# ./tools/test_ferries.ps1 -Season
# ./tools/test_ferries.ps1 -Season -Psp -ComparePc -PspDev G:/pspsdk_n
# ./tools/test_ferries.ps1 -NoFerry
# ./tools/test_ferries.ps1 -NoFerry -Psp -ComparePc -PspDev G:/pspsdk_n
# ./tools/test_ferries.ps1 -NoFerry -RoadOptions 1
param([string]$Game='Russia/GPS_VEC',
      [string[]]$Cases=@('aldan','aldan-west','magadan','bestyakh','aldan-foot','aldan-bike',
                         'lena','lena-west','lena-foot','lena-bike','anadyr',
                         'baltic','sakhalin','sakhalin-foot','moscow-baltic','moscow-sakhalin',
                         'yakutsk-magadan','moscow-magadan','a290','a384','a384-west'),
      [switch]$Psp,
      [string]$PspDev=$env:PSPDEV,
      [string]$Emulator='.local/emu/PPSSPPWindows64.exe',
      [int]$TimeoutSeconds=1200,
      [switch]$NoBuild,
      [switch]$Season,
      [switch]$NoFerry,
      [ValidateRange(0,7)][int]$RoadOptions=0,
      [switch]$ComparePc)

$ErrorActionPreference='Stop'
$PSNativeCommandUseErrorActionPreference=$false
$previousPath=$env:PATH
$previousDev=$env:PSPDEV
Push-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
try {
    if ($ComparePc -and !$Psp) {throw 'Use -ComparePc with -Psp after a PC run with the same cases.'}
    if ($NoFerry -and !$PSBoundParameters.ContainsKey('Cases')) {
        $Cases=@('lena','lena-foot','lena-bike','noferry-lena','noferry-lena-foot','noferry-lena-bike',
                 'sakhalin','sakhalin-foot','noferry-sakhalin','noferry-sakhalin-foot',
                 'magadan','noferry-magadan','noferry-winter-sakhalin',
                 'noferry-winter-lena','noferry-winter-lena-foot','noferry-winter-lena-bike',
                 'noferry-a384','noferry-a290','profile-lena','profile-sakhalin')
    }
    if ($Season -and !$PSBoundParameters.ContainsKey('Cases')) {
        if (!$NoFerry) { $Cases=@() }
        $Cases+=@('lena','winter-lena','winter-lena-west','mixed-lena',
                 'winter-lena-foot','mixed-lena-foot','winter-lena-bike','mixed-lena-bike','switch-lena',
                 'anadyr','winter-anadyr','winter-anadyr-foot','winter-anadyr-bike',
                 'summer-vilyuy','winter-vilyuy','summer-onega','winter-onega',
                 'aldan','winter-aldan','magadan','winter-magadan',
                 'summer-omolon','winter-omolon','winter-omsukchan','switch-omolon','summer-kolyma','winter-kolyma',
                 'switch-anadyr','winter-a384','winter-sakhalin','winter-sakhalin-foot','winter-baltic',
                 'winter-moscow-baltic')
    }
    $Cases=@($Cases -split ',' | Select-Object -Unique)
    if (!$Cases.Count -or ($Cases -notmatch '^[a-z0-9-]+$')) {throw 'Expected ferry test names'}
    $options=$NoFerry -or $RoadOptions -or !!($Cases -match '^(noferry|profile)-')
    $build=if ($options) {'build/options-ferry'} else {'build/bench-ferries'}
    $bench=(New-Item -ItemType Directory -Force -Path $build).FullName
    $seasonal=$Season -or !!($Cases -match '^(noferry-)?(winter|mixed|switch)-')
    $work=if ($RoadOptions) {
        (New-Item -ItemType Directory -Force -Path "$bench/opt$RoadOptions").FullName
    } elseif ($seasonal -and !$options) {
        (New-Item -ItemType Directory -Force -Path "$bench/season").FullName
    } else { $bench }
    $exe="$work/test_ferries.exe"
    if ($Psp) {
        $emulatorFile=Get-Item -LiteralPath $Emulator
        if (!$NoBuild) {
            if ($PspDev) {
                $env:PSPDEV=$PspDev
                $env:PATH="$PspDev/bin;$env:PATH"
            }
            make -s BENCH=4 BUILD=$build
            if ($LASTEXITCODE) {throw 'PSP ferry test build failed'}
        }
        $out="$work/stick"
        New-Item -ItemType Directory -Force -Path "$out/PSP/SYSTEM" | Out-Null
        Set-Content -LiteralPath "$out/PSP/SYSTEM/ppsspp.ini" -Encoding ASCII -Value @'
[Sound]
GameVolume = 0
[Graphics]
FrameSkip = 0
AutoFrameSkip = False
InternalResolution = 1
[SystemParam]
PSPModel = 0
'@
    } else {
        $out=(New-Item -ItemType Directory -Force -Path "$work/pc").FullName
        if (!$NoBuild) {
            $src=@(
                'src/psp/app/lang.c'
                'src/psp/map/catalog.c','src/psp/map/map.c','src/psp/map/map_io.c','src/psp/map/region_tiles.c','src/psp/map/vector.c'
                'src/psp/nav/journey.c','src/psp/nav/borders.c','src/psp/nav/route.c','src/psp/nav/region_route.c'
                'src/psp/nav/nav.c','src/psp/nav/reacquire.c','src/psp/nav/maneuver.c','src/psp/nav/heading.c'
                'src/psp/search/street_names.c','src/psp/search/translit.c','src/psp/search/address.c','src/psp/search/search.c'
                'src/psp/ui/font.S'
            )
            gcc -O2 -Wall -Wextra -Werror -std=c11 -Isrc/psp/include tests/test_ferries.c @src -lz -lm -o $exe
            if ($LASTEXITCODE) {throw 'PC ferry test build failed'}
        }
    }
    $result="$out/ferries.tsv"
    $legs="$out/ferry-legs.tsv"
    $summary="$out/ferries-result.txt"
    $log="$out/ppsspp.log"
    foreach ($old in $result,$legs,$summary,$log) {
        if (Test-Path -LiteralPath $old -PathType Leaf) { Remove-Item -LiteralPath $old }
    }

    $gameRoot=(Resolve-Path -LiteralPath $Game).Path
    $run=(New-Item -ItemType Directory -Path "$work/game-$([guid]::NewGuid().ToString('N'))").FullName
    try {
        $files='map.bin','name.txt','area.bin','addresses.bin','tiles.bin','tiles.nam','tiles.lbl',
               'roads1.bin','roads2.bin','roads4.bin','seasons.bin'
        if ($RoadOptions) { $files+='opt1.bin','opt2.bin','opt4.bin' }
        foreach ($kind in 'maps','links') {
            New-Item -ItemType Directory -Path "$run/$kind" | Out-Null
            $folders=@(Get-ChildItem -LiteralPath "$gameRoot/$kind" -Directory |
                       Where-Object { !$_.Name.StartsWith('.') })
            if ($kind -eq 'maps') { $mapCount=$folders.Count }
            foreach ($folder in $folders) {
                if ($kind -eq 'links' -and $folder.Name -match '^(winter|opt[1-7])$') {continue}
                $destination="$run/$kind/$($folder.Name)"
                New-Item -ItemType Directory -Path $destination | Out-Null
                foreach ($file in Get-ChildItem -LiteralPath $folder.FullName -File) {
                    if ($files -contains $file.Name) {
                        New-Item -ItemType HardLink -Path "$destination/$($file.Name)" -Target $file.FullName | Out-Null
                    }
                }
                $extra=Join-Path $folder.FullName 'winter'
                if ($seasonal -and (Test-Path -LiteralPath $extra -PathType Container)) {
                    New-Item -ItemType Directory -Path "$destination/winter" | Out-Null
                    foreach ($file in Get-ChildItem -LiteralPath $extra -File) {
                        if ($file.Name -match '^roads[124]\.bin$' -or ($RoadOptions -and $file.Name -match '^opt[124]\.bin$')) {
                            New-Item -ItemType HardLink -Path "$destination/winter/$($file.Name)" -Target $file.FullName | Out-Null
                        }
                    }
                }
            }
        }
        # A missing profile must never masquerade as an access restriction.
        $profiles=$Cases | ForEach-Object {
            if ($_ -like 'profile-*') {1,2,4}
            elseif ($_ -like '*-foot') {2} elseif ($_ -like '*-bike') {4} else {1}
        } | Sort-Object -Unique
        $sets=@('links')
        if ($seasonal) {
            $sets+='links/winter'
            New-Item -ItemType Directory -Path "$run/links/winter" | Out-Null
        }
        foreach ($set in $sets) {
            $winter=$set -eq 'links/winter'
            $base=$set
            if ($RoadOptions) {
                $base="$set/opt$RoadOptions"
                New-Item -ItemType Directory -Path "$run/$base" | Out-Null
            }
            foreach ($mode in $profiles) {
                $file="$base/borders$mode.bin"
                $stream=[IO.File]::OpenRead("$gameRoot/$file")
                try {
                    $header=[byte[]]::new(120)
                    if ($stream.Read($header,0,120) -ne 120 -or
                        [Text.Encoding]::ASCII.GetString($header,0,4) -notin 'BDR1','BDR2' -or
                        [BitConverter]::ToInt32($header,4) -ne $mode -or
                        [BitConverter]::ToInt32($header,116) -ne (2*$RoadOptions+[int]$winter)) {
                        throw "Wrong profile, options or season in $file"
                    }
                } finally { $stream.Dispose() }
                New-Item -ItemType HardLink -Path "$run/$file" -Target "$gameRoot/$file" | Out-Null
            }
        }
        $list=if ($RoadOptions) {@($RoadOptions)+$Cases} else {$Cases}
        Set-Content -LiteralPath "$run/cases.txt" -Value $list -Encoding ASCII
        Write-Host "Running $($Cases.Count) ferry tests with $mapCount maps. Results: $result"
        if ($Psp) {
            Copy-Item -LiteralPath "$bench/GPS_APP/EBOOT.PBP" -Destination $run
            $argsList=@('--windowed','--graphics=directx11','--no-save-config','--no-recent',
                "--memstick=""$out""",'--xres=480','--yres=272',"--log=""$log""",
                '--loglevel=4',"""$run/EBOOT.PBP""")
            $p=Start-Process -FilePath $emulatorFile.FullName -WorkingDirectory $emulatorFile.DirectoryName -WindowStyle Hidden -ArgumentList $argsList -PassThru
            try {
                $deadline=[DateTime]::UtcNow.AddSeconds($TimeoutSeconds)
                while (!$p.HasExited -and [DateTime]::UtcNow -lt $deadline) {
                    if (Test-Path -LiteralPath $summary -PathType Leaf) {break}
                    Start-Sleep -Milliseconds 500
                }
            } finally {
                if (!$p.WaitForExit(1500)) { $p.Kill(); $p.WaitForExit() }
                $p.Dispose()
            }
        } else {
            Push-Location -LiteralPath $run
            try { & $exe } finally { Pop-Location }
        }
        if (!(Test-Path -LiteralPath $summary)) {throw "Incomplete test, see $out"}
        $report=(Get-Content -LiteralPath $summary -Raw).Trim()
        Write-Host $report
        $data=@(Import-Csv -Encoding utf8 -Delimiter ([char]9) -LiteralPath $result)
        $sections=@(Import-Csv -Encoding utf8 -Delimiter ([char]9) -LiteralPath $legs)
        $data | Format-Table test,mode,parts,ferries,travelled_dm,water_dm,plan_us,gap_m,status
        $failed=@($data | Where-Object {
            $_.status -notin 'ok','blocked' -or ($_.status -eq 'ok' -and
             ([int]$_.arrived -ne 1 -or $_.ferries -ne $_.sailed -or [long]$_.planned_dm -ne [long]$_.travelled_dm))
        })
        $badLegs=@($sections | Where-Object { $_.status -ne 'ok' })
        if ($failed.Count -or $badLegs.Count -or $data.Count -ne $Cases.Count -or
            !$report.StartsWith("maps=$mapCount incomplete=0 tests=$($Cases.Count) failed=0 ") -or
            (Compare-Object -ReferenceObject $Cases -DifferenceObject @($data.test))) {
            throw "Ferry verification failed. See $result and $legs"
        }
        if ($ComparePc) {
            # Timing and memory allocation are platform-specific. Check every
            # other field, including handoff coordinates and leg order.
            foreach ($name in 'ferries.tsv','ferry-legs.tsv') {
                $reference=@(Import-Csv -Encoding utf8 -Delimiter ([char]9) -LiteralPath "$work/pc/$name")
                $actual=@(Import-Csv -Encoding utf8 -Delimiter ([char]9) -LiteralPath "$out/$name")
                if ($reference.Count -ne $actual.Count) {throw "$name row counts differ on PC and PSP"}
                if (!$reference.Count) {continue}
                $fields=@($reference[0].PSObject.Properties.Name | Where-Object {$_ -notin 'plan_us','switch_us','heap_used'})
                $delta=Compare-Object -ReferenceObject $reference -DifferenceObject $actual -Property $fields -SyncWindow 0
                if ($delta) {
                    $delta | Format-Table
                    throw "$name differs between PC and PSP"
                }
                Write-Host "$name agrees on PC and PSP ($($actual.Count) rows)"
            }
        }
    } finally {
        $resolved=(Resolve-Path -LiteralPath $run).Path
        if ((Split-Path -Parent $resolved) -eq $work -and
            (Split-Path -Leaf $resolved) -match '^game-[a-f0-9]{32}$') {
            Remove-Item -LiteralPath $resolved -Recurse -Force
        }
    }
} finally {
    $env:PATH=$previousPath
    $env:PSPDEV=$previousDev
    Pop-Location
}
