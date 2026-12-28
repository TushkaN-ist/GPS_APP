#requires -Version 7.2
param([string]$Output='Russia',[string[]]$Regions,[string]$Tool='build/tools/GpsTools.exe')
$ErrorActionPreference='Stop'
Push-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
try {
    . "$PSScriptRoot/russia.ps1"
    $installed=Get-RussiaInstalled "$Output/GPS_VEC"
    $sources=@(Get-RussiaSources | Where-Object { !$_.m5 })
    if ($Regions) {
        $Regions=$Regions -split ','
        foreach ($code in $Regions) {
            if ($code -notin $sources.slug) { throw "Unknown standalone region $code" }
        }
        $sources=@($sources | Where-Object slug -in $Regions)
    }
    New-Item -ItemType Directory -Force 'releases/Russia','build/russia/logs' | Out-Null
    foreach ($source in $sources) {
        $ids=foreach ($title in $source.titles) {
            if (!$installed.ContainsKey($title)) { throw "Missing $title" }
            $installed[$title].Name
        }
        $zip="releases/Russia/$($source.slug).zip"
        $log="build/russia/logs/$($source.slug)-zip.log"
        & $Tool region --root $Output --out $zip --maps ($ids -join ',') *> $log
        if ($LASTEXITCODE) {throw "Could not package $zip, see $log"}
        Get-Content -LiteralPath $log -Tail 1
    }
} finally { Pop-Location }
