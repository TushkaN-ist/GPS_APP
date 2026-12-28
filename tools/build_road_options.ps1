#requires -Version 7.2
param([ValidateSet("Tags","Graph","Profiles")][string]$Stage="Profiles",
    [string]$Game="Russia/GPS_VEC",[string]$Work="build/options",
    [string]$Engine="Exporter/engine/map_export.exe",[string]$Native="Exporter/engine/native/road_options.exe",
    [string]$Manifest="build/borders/manifest.tsv",[string[]]$Networks,
    [ValidateRange(1,8)][int]$Jobs=3,[switch]$Reuse,[long]$MinBytes=0,[long]$MaxBytes=[long]::MaxValue)
$ErrorActionPreference='Stop'
Push-Location (Split-Path -Parent $PSScriptRoot)
try {
    $root=$pwd.Path
    $work=[IO.Path]::GetFullPath($Work,$root)
    $game=(Get-Item $Game).FullName
    $exe=if($Stage -ne 'Profiles'){(Get-Item $Engine).FullName}else{(Get-Item $Native).FullName}
    $list=foreach($g in (Import-Csv $Manifest -Delimiter ([char]9) | Group-Object network)){
        $id=$g.Name
        if($Networks -and $id -notin ($Networks -split ',')){continue}
        if ($id -notmatch '^(m5|osm-[a-z0-9-]+)$'){throw "Unexpected id $id"}
        $rel=if($id -eq 'm5'){'links/m5'}else{"maps/$id"}
        $src=@($g.Group.file)
        if ($id -eq 'osm-krym' -and (Test-Path build/ferries/crimea/crimea-a290.osm.pbf)){
            $src=@((Get-Item build/ferries/crimea/crimea-a290.osm.pbf).FullName)
        }
        $scratch="$work/roads/$id"
        [IO.Directory]::CreateDirectory($scratch)|Out-Null
        $target="$work/stage/GPS_VEC/$rel"
        if ($Stage -eq 'Tags'){
            [pscustomobject]@{args=@('road_tags',"$game/$rel/map.bin","$scratch/tags.raw.tmp")+$src
                file="$scratch/tags.raw";size=($src|Get-Item|Measure-Object -Property Length -Sum).Sum;log="$scratch/tags.log"}
        } else {
            foreach($prefix in '','winter/'){
                $raw="$scratch/$($prefix)raw.bin"
                if ($Stage -eq 'Graph'){
                    if($prefix -and !(Test-Path "$game/$rel/seasons.bin")){continue}
                    $meta=[IO.File]::ReadAllBytes("$game/$rel/map.bin")
                    $lat=[BitConverter]::ToDouble($meta,8).ToString('R',[CultureInfo]::InvariantCulture)
                    $lon=[BitConverter]::ToDouble($meta,16).ToString('R',[CultureInfo]::InvariantCulture)
                    $flag=if ($prefix){'--winter'} else {'--no-winter'}
                    [pscustomobject]@{args=@('region_graph','--wide','--max-segment','300',$flag,'--center',$lat,$lon,'--out',"$scratch/$prefix")+$src
                        file=$raw;size=($src|Get-Item|Measure-Object -Property Length -Sum).Sum;log="$scratch/$($prefix.Replace('/',''))graph.log"}
                    continue
                }
                foreach($mode in 1,2,4){
                    $path="$game/$rel/$($prefix)roads$mode.bin"
                    if(!(Test-Path -LiteralPath $path)){if ($prefix){continue};throw $path}
                    [IO.Directory]::CreateDirectory("$target/$prefix")|Out-Null
                    $out="$target/$($prefix)opt$mode.bin"
                    $log=if($prefix){"$scratch/winter$mode.log"}else{"$scratch/opt$mode.log"}
                    [pscustomobject]@{args=@($path,"$scratch/tags.raw","$out.tmp",$raw);file=$out;size=(Get-Item $path).Length;log=$log}
                }
            }
        }
    }
    if(!$list){throw 'Empty source list'}
    $issues=@($list|Sort-Object size -Descending|ForEach-Object -Parallel {
        $ErrorActionPreference='Stop'
        $item=$_
        $params=$item.args
        $file=$item.file
        if ($item.size -lt $using:MinBytes -or $item.size -gt $using:MaxBytes){return}
        if($using:Reuse -and (Test-Path -LiteralPath $file)){return}
        try{
            Write-Host "$(Get-Date -Format HH:mm:ss) $file"
            & $using:exe @params *> $item.log
            if ($LASTEXITCODE){throw "Error $LASTEXITCODE in $($item.log)"}
            if($using:Stage -ne 'Graph'){
                if ((Test-Path -LiteralPath $file) -and (Get-Item -LiteralPath $file).Length -eq (Get-Item -LiteralPath "$file.tmp").Length -and
                    (Get-FileHash -LiteralPath $file).Hash -eq (Get-FileHash -LiteralPath "$file.tmp").Hash) {
                    Remove-Item -LiteralPath "$file.tmp"
                } else {
                    [IO.File]::Move("$file.tmp",$file,$true)
                    Write-Host "Updated $file"
                }
            }
        }catch{"$file $_"}
    } -ThrottleLimit $Jobs)
    if($issues.Count){throw ($issues -join [Environment]::NewLine)}
}finally{Pop-Location}
