# Shared by the build and packaging commands. Run from the project root.
function Get-RussiaSources {
    foreach ($row in Import-Csv data/russia.csv) {
        $slug = $row.slug
        if ($slug -notmatch '^[a-z_]+$' -or $row.district -notmatch '^[a-z_]+$' -or $row.base -notmatch '^[a-z_]*$') {
            throw "Invalid source ID in data/russia.csv ($slug)"
        }
        $relative = "russia/$($row.district)_federal_district/$slug"
        $local = if ($row.base) { $row.base } else { "russia/$slug" }
        # The two stub extracts in the southern district do not support both navigation and address search.
        if ($slug -in 'crimea_republic','sevastopol') {
            $code = $slug.Replace('_republic','')
            $relative = "europe/ukraine/$code"
            $local = "russia/$code-full"
        }
        $titles = if ($row.parts) { $row.parts.Split('|') } else { $row.name }
        [pscustomobject]@{
            slug=$slug; name=$row.name; titles=@($titles)
            url="https://download.openstreetmap.fr/extracts/$relative.osm.pbf"
            file=[IO.Path]::GetFullPath("data/osm/$local.osm.pbf", (Get-Location).Path)
            m5=[bool]($row.base -and $row.base -ne 'nizhny_novgorod')
        }
    }
}

function Get-RussiaInstalled([string]$Game) {
    $result = @{}
    foreach ($folder in Get-ChildItem -LiteralPath "$Game/maps" -Directory) {
        if ($folder.Name.StartsWith('.')) { continue }
        $title = (Get-Content -LiteralPath "$($folder.FullName)/name.txt" -Raw -Encoding utf8).Trim()
        if ($result.ContainsKey($title)) { throw "Duplicate map title $title" }
        $result[$title] = $folder
    }
    return $result
}

function Get-RussiaM5Files {
    foreach ($file in 'map.bin','tiles.bin','tiles.nam','tiles.lbl','roads1.bin','roads2.bin','roads4.bin','MAP-LICENSE.txt') {
        "links/m5/$file"
    }
    if (Test-Path -LiteralPath 'Vector/GPS_VEC/links/m5/seasons.bin') {
        'links/m5/seasons.bin'
        $directory=[IO.File]::ReadAllBytes((Resolve-Path 'Vector/GPS_VEC/links/m5/seasons.bin'))
        foreach ($mode in 1,2,4) {
            if ([BitConverter]::ToUInt32($directory,16+4*($mode -shr 1))) {"links/m5/winter/roads$mode.bin"}
        }
    }
    foreach ($file in 'tiles.trk','opt1.bin','opt2.bin','opt4.bin','winter/opt1.bin','winter/opt2.bin','winter/opt4.bin','transit.bin','parking.bin') {
        if (Test-Path -LiteralPath "Vector/GPS_VEC/links/m5/$file") { "links/m5/$file" }
    }
    foreach ($id in 'moscow','ryazan','mordovia','penza','ulyanovsk','samara','tolyatti','syzran') {
        foreach ($file in 'map.bin','area.bin','name.txt','addresses.bin','MAP-LICENSE.txt') { "maps/$id/$file" }
    }
}
