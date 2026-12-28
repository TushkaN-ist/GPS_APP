#requires -Version 7.2
# Exercise the modal waypoint editor on a private PSP-1000 Memory Stick.
param(
    [string]$Game='Vector/GPS_VEC',
    [string]$Toolchain='E:/msys64/mingw64',
    [string]$PspDev='G:/pspsdk_n',
    [string]$Emulator='.local/emu/PPSSPPWindows64.exe',
    [int]$TimeoutSeconds=90,
    [switch]$NoBuild
)
$ErrorActionPreference='Stop'
$oldPath=$env:PATH
$oldDev=$env:PSPDEV
Push-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
try {
    $base=(New-Item -ItemType Directory -Force 'build/waypoints/editor').FullName
    $work=(New-Item -ItemType Directory "$base/$([guid]::NewGuid().ToString('N'))").FullName
    $build='build/waypoints/editor/psp'
    $root=(Get-Item -LiteralPath $Game).FullName
    $dir="$work/game"
    $stick="$work/stick"
    New-Item -ItemType Directory "$dir/links","$dir/maps","$stick/PSP/SYSTEM"|Out-Null
    Write-Host "Reports in $work"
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
    try {
        $null=New-Item -ItemType Directory -Path "$dir/languages"
        Copy-Item -LiteralPath 'assets/en.ini' -Destination "$dir/languages"
        foreach ($target in $files.Keys) {
            New-Item -ItemType HardLink -Path $target -Target $files[$target] | Out-Null
        }
        $env:PSPDEV=$PspDev
        $env:PATH="$PspDev/bin;$Toolchain/bin;$oldPath"
        if(!$NoBuild){
            # Retest both inline implementations even on SDK Make with one-second timestamps.
            & make -s -W src/psp/nav/waypoints.inc -W src/psp/app/waypoint_editor.inc BENCH=11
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
        Get-Content -LiteralPath "$stick/ui.txt" -Encoding utf8
        if ((Get-Content -LiteralPath "$stick/result.txt") -ne 'errors=0'){throw "PSP editor test failed in $work"}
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
