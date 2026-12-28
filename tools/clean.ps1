# Only disposable outputs from this project's build scripts. Keep map preparation
# separate because regenerating the graph and geometry can take hours.
[CmdletBinding(SupportsShouldProcess)]
param([switch]$IncludeMapCache, [switch]$KeepTools)
$ErrorActionPreference = 'Stop'
$root = (Get-Item -LiteralPath (Split-Path -Parent $PSScriptRoot)).FullName
$build = Join-Path $root 'build'
if (!(Test-Path -LiteralPath $build -PathType Container)) { return }
if ((Get-Item -LiteralPath $build -Force).Attributes -band [IO.FileAttributes]::ReparsePoint) {
    throw "Refusing to clean a linked directory: $build"
}
# Never traverse a junction, including an ancestor of a nested test run.
function Get-GeneratedFolder([string]$Relative) {
    $parent = $build
    foreach ($part in $Relative.Split('/')) {
        if ($part -notmatch '^[a-z0-9_-]+$') { throw "Invalid folder: $Relative" }
        $path = Join-Path $parent $part
        if (!(Test-Path -LiteralPath $path -PathType Container)) { return }
        $item = Get-Item -LiteralPath $path -Force
        if ($item.Parent.FullName -ne $parent -or $item.FullName -ne $path -or
            ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw "Unexpected directory or link: $path"
        }
        $parent = $item.FullName
    }
    $item
}

$folders = @('psp-vector','bench-vector','tests','dotnet','exporter_ui','vector',
             'timetable/tests','timetable/compiler','timetable/export','railclock/compiler',
             'railclock/updater-obj','international/verify','international/compiler')
if (!$KeepTools) { $folders += 'tools','export_engine' }
if ($IncludeMapCache) {
    $folders += 'geometry','borders/cache','region','regional','moscow','samara','m5','city','tolyatti','syzran'
}
# The benchmark roots can also contain local analysis scripts. Only remove
# the generated PSP objects, test executable and per-run Memory Sticks.
$targets = @(
    foreach ($name in $folders) { Get-GeneratedFolder $name }
    foreach ($name in 'parking/bench','settings/bench','lastmile/bench','international/test',
                      'waypoints/test','waypoints/editor') {
        $base = Get-GeneratedFolder $name
        if (!$base) { continue }
        foreach ($child in Get-ChildItem -LiteralPath $base.FullName -Force) {
            if ($child.PSIsContainer -and $child.Name -match '^(psp|[a-f0-9]{32})$') {
                Get-GeneratedFolder "$name/$($child.Name)"
            } elseif (!$child.PSIsContainer -and $child.Name -eq 'test.exe') {
                $child
            }
        }
    }
)
foreach ($item in $targets) {
    if (($item.Attributes -band [IO.FileAttributes]::ReparsePoint) -or
        ($item.PSIsContainer -and (Get-ChildItem -LiteralPath $item.FullName -Recurse -Force -Attributes ReparsePoint |
            Select-Object -First 1))) {
        throw "Unexpected link: $($item.FullName)"
    }
}
foreach ($item in $targets) {
    if ($PSCmdlet.ShouldProcess($item.FullName,'Remove generated output')) {
        Remove-Item -LiteralPath $item.FullName -Recurse:$item.PSIsContainer -Force
    }
}
