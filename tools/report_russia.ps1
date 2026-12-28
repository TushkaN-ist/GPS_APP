#requires -Version 7.2
param([string]$Game='Russia/GPS_VEC')
$ErrorActionPreference='Stop'
Push-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
try {
    . "$PSScriptRoot/russia.ps1"
    New-Item -ItemType Directory -Force build/russia | Out-Null
    $log='build/russia/maps-test.log'
    & "$PSScriptRoot/test_russia.ps1" -Game $Game *> $log
    $tests=@{}
    foreach ($line in Get-Content -LiteralPath $log) {
        if ($line -match '^maps/([^/]+)/map.bin .* pages=(\d+)/\d+ houses=(\d+)/\d+ duplicates=0 ambiguous=(\d+) alternatives=(\d+) tiles=(\d+)/\d+ detailed=\d+ car=([.\d]+)m foot=([.\d]+)m bike=([.\d]+)m OK rc=0$') {
            $tests[$Matches[1]]=$Matches
        }
    }
    $installed=Get-RussiaInstalled $Game
    $byTitle=@{}
    $sources=@(Get-RussiaSources | Where-Object { !$_.m5 })
    foreach ($source in $sources) {
        foreach ($title in $source.titles) {
            if (!$installed.ContainsKey($title)) { throw "Missing $title" }
            $byTitle[$title]=$source.slug
        }
    }
    $m5=@(Get-RussiaM5Files | Where-Object { $_ -like 'maps/*/name.txt' } | ForEach-Object { $_.Split('/')[1] })
    foreach ($id in $m5) { if (!$tests.ContainsKey($id)) {throw "Missing M5 map $id"} }
    if ($installed.Count -ne ($byTitle.Count+$m5.Count)) {throw "Unexpected maps, see $Game/maps"}
    $catalogue=foreach ($title in $installed.Keys|Sort-Object) {
        $folder=$installed[$title]
        $id=$folder.Name
        if (!$tests.ContainsKey($id)) {throw "Missing test for $id in $log"}
        $test=$tests[$id]
        $pack=if ($id -in $m5) {'m5'} else {$byTitle[$title]}
        if (!$pack) {throw "Unrecognized map $title"}
        $size=(Get-ChildItem -LiteralPath $folder.FullName -File -Recurse|Measure-Object -Property Length -Sum).Sum
        [pscustomobject]@{
            'Карта'=$title; 'Пакет'=$pack; 'Папка'=$id; 'Байт в папке карты'=$size
            'Страниц поиска'=[int]$test[2]; 'Адресов'=[int]$test[3]; 'Неоднозначных номеров'=[int]$test[4]
            'Дополнительных позиций'=[int]$test[5]; 'Тайлов проверено'=[int]$test[6]
            'Авто, м'=[double]$test[7]; 'Пешком, м'=[double]$test[8]; 'Велосипед, м'=[double]$test[9]
        }
    }
    $catalogue | Export-Csv 'docs/benchmarks/russia-021.csv' -NoTypeInformation -Encoding utf8BOM -Delimiter ';'
    $catalogue | Measure-Object -Property 'Страниц поиска','Адресов','Неоднозначных номеров','Дополнительных позиций','Тайлов проверено' -Sum | Format-Table Property,Count,Sum
    $root='releases/Russia'
    $lines=@(
        '# GPS Vector 0.21 · карты по регионам'
        ''
        'Установите [навигатор с М5](../GPS-PSP-Vector-0.21.zip) или используйте уже установленную версию 0.21. Распакуйте выбранные ZIP в PSP/GAME с объединением папки GPS_VEC. В них только данные карт. Меню открывается по L + R. Для перехода по страницам нажимайте влево и вправо.'
        ''
        'Новые региональные архивы включают настройки маршрута и доступные линии транспорта. Для ранее установленных сезонных карт используйте [обновление маршрутов](../GPS-PSP-Vector-Routes-0.21.zip), затем [индексы переходов](../GPS-PSP-Vector-Borders-0.21.zip). Если уже установлена версия с выбором маршрута, хватит [обновления транспорта](../GPS-PSP-Vector-Transit-0.21.zip). [Управление и ограничения](../../docs/Routes.md).'
        ''
        'Чтобы обновить старые карты, распакуйте [дороги и индексы обоих сезонов](../GPS-PSP-Vector-Seasons-0.21.zip). Для каждой установленной карты сохраните файлы из её папки вместе с вложенной папкой winter, если она есть. [Выбор сезона и ограничения](../../docs/Seasons.md). После этого примените обновления маршрутов и индексов.'
        ''
        'Для поездок между картами распакуйте [обновление со сквозной маршрутизацией](../GPS-PSP-Vector-Borders-0.21.zip) и установите регионы по пути. Откройте начальную карту, нажмите L + R, выберите карту назначения и нажмите треугольник. Общее число записей включает перекрытия. Колонка «Доп. позиции» показывает, сколько вариантов потерялось бы при выборе одной точки на номер в каждой строке поиска.'
        ''
        '[Контрольные суммы](SHA256SUMS.txt) · [Сводка и ограничения](../../docs/Russia.md) · [Подробная проверка](../../docs/benchmarks/russia-021.csv)'
        ''
        '| Регион и ZIP | Карт | Адресов | Доп. позиции | ZIP, МиБ | На карте памяти, МиБ |'
        '|---|---:|---:|---:|---:|---:|'
    )
    $checksums=foreach ($source in $sources|Sort-Object name) {
        $name="$($source.slug).zip"
        $zip=Get-Item -LiteralPath "$root/$name"
        $rows=@($catalogue|Where-Object 'Пакет' -eq $source.slug)
        $addresses=($rows|Measure-Object -Property 'Адресов' -Sum).Sum
        $positions=($rows|Measure-Object -Property 'Дополнительных позиций' -Sum).Sum
        $unpacked=($rows|Measure-Object -Property 'Байт в папке карты' -Sum).Sum
        $lines+=("| [$($source.name)]($name) | $($rows.Count) | $addresses | $positions | {0:F1} | {1:F1} |" -f ($zip.Length/1MB),($unpacked/1MB))
        "$((Get-FileHash -LiteralPath $zip.FullName).Hash.ToLowerInvariant())  $name"
    }
    $lines | Set-Content -LiteralPath "$root/README.md" -Encoding utf8
    $checksums | Sort-Object { $_.Substring(66) } | Set-Content -LiteralPath "$root/SHA256SUMS.txt" -Encoding ascii
} finally { Pop-Location }
