#requires -Version 7.2
# Firmware settings editor stress test using an isolated PPSSPP Memory Stick.
param(
    [string]$Game='Vector/GPS_VEC',
    [string]$PspDev='G:/pspsdk_n',
    [string]$Emulator='.local/emu/PPSSPPWindows64.exe',
    [int]$TimeoutSeconds=180,
    [switch]$NoBuild
)
$ErrorActionPreference='Stop'
$oldPath=$env:PATH
$oldDev=$env:PSPDEV
Push-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
try {
    $base=(New-Item -ItemType Directory -Force 'build/settings/bench').FullName
    $work=(New-Item -ItemType Directory "$base/$([guid]::NewGuid().ToString('N'))").FullName
    $build='build/settings/bench/psp'
    $root=(Get-Item -LiteralPath $Game).FullName
    $dir="$work/game"
    $stick="$work/stick"
    New-Item -ItemType Directory "$dir/languages","$stick/PSP/SYSTEM"|Out-Null
    'BENCH=13' | Set-Content -Encoding ascii -LiteralPath "$stick/settings-bench-only.txt"
    Write-Host "Reports in $work"
    $files=@{}
    # Exercise 16-character pack identifiers through the actual editor.
    'NAME=Long name test'|Set-Content -Encoding ascii -LiteralPath "$dir/languages/abcdefghijklmnop.ini"
    $files["$dir/voice_abcdefghijklmnop.bin"]="$root/voice_ru.bin"
    foreach ($subdir in 'maps/moscow','links/m5','links/m5/winter') {
        $dst=New-Item -ItemType Directory -Path "$dir/$subdir"
        foreach ($file in Get-ChildItem -LiteralPath "$root/$subdir" -File) {
            if ($file.Name -in 'map.bin','name.txt','area.bin','addresses.bin','tiles.bin','tiles.lbl','tiles.nam',
                'roads1.bin','roads2.bin','roads4.bin','opt1.bin','opt2.bin','opt4.bin','seasons.bin',
                'transit.bin','scheduled.bin','schedule.bin','railtime.bin') {
                $files["$($dst.FullName)/$($file.Name)"]=$file.FullName
            }
        }
    }
    try {
        foreach ($target in $files.Keys) {
            New-Item -ItemType HardLink -Path $target -Target $files[$target] | Out-Null
        }
        $env:PSPDEV=$PspDev
        $env:PATH="$PspDev/bin;$oldPath"
        if(!$NoBuild){
            & make -s -W Makefile BENCH=13
            if ($LASTEXITCODE){throw 'Settings PSP test build failed'}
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
        $summary=Get-Content -LiteralPath "$stick/result.txt"
        $rows=@(Import-Csv -Encoding utf8 -Delimiter ([char]9) -LiteralPath "$stick/settings.tsv")
        Write-Host $summary
        $rows | Group-Object mode,status | Format-Table Name,Count | Out-Host
        $rows | Where-Object { $_.status -ne 'ok' } | Select-Object -First 10 | Format-Table | Out-Host
        if ($summary -ne 'startup=ok saves=128 failed=0' -or $rows.Count -ne 128 -or
            @($rows|Where-Object {$_.status -ne 'ok' -or $_.loaded -ne '1' -or $_.error -ne '0' -or
                $_.stage -ne '0' -or $_.code -ne '00000000'}).Count -or
            @($rows|Where-Object {$_.mode -eq '2'}).Count -ne 64 -or
            @($rows|Where-Object {$_.mode -eq '4'}).Count -ne 64 -or
            @($rows.transfer | Sort-Object -Unique).Count -ne 31 -or
            @($rows|Where-Object {$_.active_route -eq '1'}).Count -lt 4) {
            throw "Settings verification failed in $stick"
        }
        Write-Host "Verified $($rows.Count) successive saves and reloads in $stick"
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
