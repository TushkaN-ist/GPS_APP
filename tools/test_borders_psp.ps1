# Check cross-region plans and demo handoffs on an isolated PSP Memory Stick.
# ./tools/test_borders_psp.ps1 -PspDev G:/pspsdk_n -ExpectedCount 94
param([string]$Game='Russia/GPS_VEC',
      [string]$Emulator='.local/emu/PPSSPPWindows64.exe',
      [string]$PspDev=$env:PSPDEV,
      [int]$ExpectedCount=94,
      [int]$TimeoutSeconds=1800,
      [switch]$NoBuild)
$ErrorActionPreference='Stop'
$previousPath=$env:PATH
$previousDev=$env:PSPDEV
Push-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
try {
    if (!$NoBuild) {
        if ($PspDev) {
            $env:PSPDEV=$PspDev
            $env:PATH="$PspDev/bin;$env:PATH"
        }
        make -s BENCH=3
        if ($LASTEXITCODE) {throw 'Failed to build PSP cross-region test'}
    }

    $work=(Resolve-Path -LiteralPath 'build/bench-borders').Path
    $exe=Get-Item -LiteralPath $Emulator
    $gameRoot=(Resolve-Path -LiteralPath $Game).Path
    $maps=@(Get-ChildItem -LiteralPath "$gameRoot/maps" -Directory |
            Where-Object { !$_.Name.StartsWith('.') })
    if (!$maps.Count -or ($ExpectedCount -and $maps.Count -ne $ExpectedCount)) {
        throw "Found $($maps.Count) maps in $Game, expected $ExpectedCount"
    }
    $stick="$work/stick"
    New-Item -ItemType Directory -Force "$stick/PSP/SYSTEM" | Out-Null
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
    $result="$stick/borders.tsv"
    $legs="$stick/border-legs.tsv"
    $summary="$stick/borders-result.txt"
    $log="$work/ppsspp.log"
    foreach ($old in $result,$legs,$summary,$log) {
        if (Test-Path -LiteralPath $old -PathType Leaf) { Remove-Item -LiteralPath $old }
    }

    # A test run uses its own game directory. Link only known read-only map
    # resources. No app data, settings or voice files from the installation.
    $run=Join-Path $work "game-$([guid]::NewGuid().ToString('N'))"
    New-Item -ItemType Directory -Path $run | Out-Null
    try {
        Copy-Item -LiteralPath "$work/GPS_APP/EBOOT.PBP" -Destination $run
        $files='map.bin','name.txt','area.bin','addresses.bin','tiles.bin','tiles.nam','tiles.lbl',
               'roads1.bin','roads2.bin','roads4.bin','seasons.bin'
        $folders=@{maps=$maps}
        if (Test-Path -LiteralPath "$gameRoot/links" -PathType Container) {
            $folders.links=@(Get-ChildItem -LiteralPath "$gameRoot/links" -Directory |
                             Where-Object { !$_.Name.StartsWith('.') })
        }
        foreach ($kind in $folders.Keys) {
            foreach ($folder in $folders[$kind]) {
                $destination="$run/$kind/$($folder.Name)"
                New-Item -ItemType Directory -Force -Path $destination | Out-Null
                foreach ($file in Get-ChildItem -LiteralPath $folder.FullName -File) {
                    if ($files -contains $file.Name) {
                        New-Item -ItemType HardLink -Path "$destination/$($file.Name)" -Target $file.FullName | Out-Null
                    }
                }
            }
        }

        foreach ($mode in 1,2,4) {
            $file="borders$mode.bin"
            $index=(Resolve-Path -LiteralPath "$gameRoot/links/$file").Path
            New-Item -ItemType HardLink -Path "$run/links/$file" -Target $index | Out-Null
        }

        $argsList=@('--windowed','--graphics=directx11','--no-save-config','--no-recent',
            "--memstick=""$stick""",'--xres=480','--yres=272',"--log=""$log""",
            '--loglevel=4',"""$run/EBOOT.PBP""")
        Write-Host "Testing 5 journeys across $($maps.Count) installed maps. Progress: $result"
        $p=Start-Process -FilePath $exe.FullName -WorkingDirectory $exe.DirectoryName -WindowStyle Hidden -ArgumentList $argsList -PassThru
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
        if (!(Test-Path -LiteralPath $summary) -or !(Test-Path -LiteralPath $result) -or !(Test-Path -LiteralPath $legs)) {
            throw "PPSSPP did not finish. Check $log and $result"
        }
        $report=(Get-Content -LiteralPath $summary -Raw).Trim()
        Write-Host $report
        $data=@(Import-Csv -Encoding utf8 -Delimiter ([char]9) -LiteralPath $result)
        $sections=@(Import-Csv -Encoding utf8 -Delimiter ([char]9) -LiteralPath $legs)
        $data | Format-Table target,mode,parts,switches,travelled_dm,plan_us,max_switch_us,arena,gap_m,status
        $expected=@('Petersburg-1','Petersburg-2','Petersburg-4','Vladivostok-1','Moscow-1')
        $failed=@($data | Where-Object {
            $_.status -ne 'ok' -or [int]$_.arrived -ne 1 -or [int]$_.switches -lt 1 -or
            [long]$_.travelled_dm -le 0 -or [long]$_.plan_us -le 0 -or
            [long]$_.predicted_dm -ne [long]$_.travelled_dm
        })
        $badLegs=@($sections | Where-Object {
            $_.status -ne 'ok' -or [int]$_.houses -le 0 -or [long]$_.points -le 0
        })
        $ids=@($data | ForEach-Object { "$($_.target)-$($_.mode)" })
        if ($failed.Count -or $badLegs.Count -or $data.Count -ne $expected.Count -or
            $sections.Count -ne ($data.Count+($data | Measure-Object -Property switches -Sum).Sum) -or
            !$report.StartsWith("maps=$($maps.Count) incomplete=0 failed=0 ") -or
            (Compare-Object -ReferenceObject $expected -DifferenceObject $ids)) {
            throw "PSP journey verification failed. See $result and $legs"
        }
        Write-Host "Verified $($data.Count) journeys and $($sections.Count) legs. Results: $result and $legs"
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
