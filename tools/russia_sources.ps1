#requires -Version 7.2
$ErrorActionPreference='Stop'
Push-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
try {
    . "$PSScriptRoot/russia.ps1"
    $sources=foreach ($source in Get-RussiaSources) {
        $file=Get-Item -LiteralPath $source.file
        $digest=(Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
        [pscustomobject]@{
            Region=$source.name; Id=$source.slug; Pbf=$file.Name; Bytes=$file.Length
            SHA256=$digest; Source=$source.url
        }
    }
    $sources|Export-Csv 'docs/benchmarks/russia-sources-021.csv' -NoTypeInformation -Encoding utf8BOM -Delimiter ';'
} finally { Pop-Location }
