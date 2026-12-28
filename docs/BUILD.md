# Сборка GPS Vector 0.21

Команды выполняются из корня проекта в PowerShell 7. Для запуска готового навигатора и экспортёра достаточно [инструкции пользователя](START-Vector.txt).

## Что где находится

| Путь | Назначение |
|---|---|
| `src/psp/app`, `include` | Главный цикл, настройки, языки, сон и общие заголовки |
| `src/psp/gps`, `nav` | Приёмник, кэш позиции, фильтр координат, граф, маршрут, манёвры и курс |
| `src/psp/map`, `search` | Атлас, растеризация, выбор карты, подписи улиц, адреса и избранное |
| `src/psp/ui`, `audio` | Отрисовка, панели, время суток, шрифты и голосовые подсказки |
| `src/maps/csharp` | [Конвертер OpenStreetMap](../src/maps/MapExport.csproj) и [команды обработки карт](../src/maps/csharp/Program.cs) на C# |
| `src/maps/native`, `src/maps/licenses` | Утилиты C и C++ для карт и лицензии зависимостей |
| `src/exporter` | [Windows-интерфейс](../src/exporter/README.md), оба перевода и пользовательская инструкция |
| `src/tools` | Консольные программы на C# для языков, шрифтов, иконки, голоса и выпуска ZIP |
| `assets` | Шрифты, иконка, шаблон языка и публичные звуковые наборы |
| `tools` | Сценарии сборки и проверок на PowerShell |
| `tests` | Проверки на ПК, заглушки PSP и код бенчмарка |
| [tests/fixtures](../tests/fixtures/README.md) | Совместимость с GPS1 и MSK1, исходные городские адреса для М5 и команды восстановления |
| `data/osm` | Локальные снимки OpenStreetMap |
| `data/russia.csv`, `Russia/GPS_VEC`, `releases/Russia` | [Регионы России](Russia.md), установка с картами и отдельные ZIP |
| `build` | Результаты компиляции, тесты и кэш подготовки карт |
| `Vector/GPS_VEC`, `Exporter` | Рабочие приложения. Пути сохранены для ярлыков и PPSSPP |
| `releases/v0.21` | Публичные архивы навигатора и экспортёра без карт, контрольные суммы |
| `releases` | Локальные сборки с картами и обновления для них |
| `.local` | Локальная среда, PPSSPP, RoutingKit и непубличные материалы |

## После клонирования

Для сборки EBOOT достаточно исходников, ресурсов из `assets` и PSPSDK. Команда `make` из корня проекта не требует карт. Для работы навигатора установите подготовленные карты либо соберите их по инструкции ниже.

- Утилиты и конвертер можно проверить без карт командами `./tools/test_tools.ps1` и `./tools/test_engine.ps1`. Для полного прогона `./tools/test.ps1` нужны [тестовые карты](../tests/fixtures/README.md). В Git сохранены их описания и контрольные суммы исходных выгрузок.
- Выгрузки OSM, снимки расписаний, локальные голоса, рабочие установки, виртуальные карты памяти и ZIP хранятся вне Git. Источники указаны в [описании карт России](Russia.md), [международной сборке](International.md) и [описании расписаний](../data/schedules/README.md).
- В `releases` отслеживаются список регионов и контрольные суммы архивов. После пересборки публикуйте контрольные суммы вместе с соответствующими архивами. Перед коммитом проверьте список файлов через `git status --short`.

## Навигатор

Для пересборки только EBOOT через `make` достаточно PSPSDK. Стадии `App` и `Package` автоматически собирают утилиты на C# и работают без Python. Для них нужны Windows x64, PowerShell, .NET SDK 9 и .NET Framework 4.8.

```powershell
$env:PSPDEV = 'G:/pspsdk_n'
./tools/build_vector.ps1 -Stage App
```

[Makefile](../Makefile) пишет объекты в `build/psp-vector/obj`, программу в `build/psp-vector/GPS_APP/EBOOT.PBP`. Стадия `App` обновляет EBOOT и языковой шаблон в рабочей установке и в шаблоне экспортёра. Она сохраняет установленный голос. Для публичной сборки используется `assets/voice_public.bin`.

## Утилиты на C#

Для отдельной сборки запустите [build_tools.ps1](../tools/build_tools.ps1). В `build/tools` появятся две программы. `VoicePack.exe` работает самостоятельно и входит в полную поставку, общее обновление и архив экспортёра. Примеры упаковки WAV приведены в [LANGUAGES.txt](LANGUAGES.txt).

```powershell
./tools/build_tools.ps1
./build/tools/VoicePack.exe --list --language en
./build/tools/GpsTools.exe lang --out build/check/languages
./build/tools/GpsTools.exe package --only update --out build/check/releases
```

Команда `lang` проверяет ключи и порядок аргументов в `lang_strings.h` и `lang_gps.h`. По умолчанию она обновляет `assets/en.ini`.

Для [публичного релиза без карт](#публичный-релиз-без-карт) используйте `package --only public`. Остальные варианты `package` пишут в `releases`. Например, `--only game` собирает локальный комплект М5 с обновлениями, `--only exporter` собирает только экспортёр. Остальные варианты перечислены в `GpsTools.exe --help`. Без `--only` создаются все локальные архивы при наличии данных. [Варианты дорожного графа и транспорт](Routes.md). [Сборка наземных расписаний](Timetable.md#сборка) и [локальное обновление поездов](RailTime.md#сборка).

Чтобы заново получить шрифты и иконку из `assets/Onest.ttf`, один раз подготовьте FreeType. Параметр `-WithFreeType` загружает пакет AlvorKit.FreeType.Native 2.14.3.9 из NuGet, проверяет SHA-256 и сохраняет только Windows x64 DLL в `build/tools`. После очистки каталога её нужно подготовить снова. Для обычной сборки достаточно готовых ресурсов в `assets`.

```powershell
./tools/build_tools.ps1 -WithFreeType
./build/tools/GpsTools.exe art --out build/check/art
```

Без `--out` команда `art` заменяет `font.bin`, `font_ui.bin` и `icon.png` в `assets`. Порядок символов основного шрифта используется и в атласе карт.
Оба шрифта воспроизводятся побайтно. У иконки при генерации через GDI+ немного меняется сглаживание по краям. Обычная сборка использует готовую иконку.

Для импорта OGG из уже имеющихся ZIP нужен FFmpeg. Укажите путь через `--ffmpeg` или добавьте каталог с `ffmpeg.exe` в PATH. Вариант `--marble-base` сохраняет 12 подсказок из имеющегося пакета и добавляет сообщения о прибытии и пересчёте маршрута из KDE Marble.

```powershell
./build/tools/VoicePack.exe --import ru_0.voice.zip voice_local.bin
./build/tools/VoicePack.exe --import Russian-Karfly.zip voice_new.bin --marble-base base.bin
```

Используйте личные наборы локально. Для публичного выпуска подготовьте записи с разрешением на распространение.

## Экспортёр

Для интерфейса нужны Windows x64, .NET SDK 9 и .NET Framework 4.8. Движок использует .NET 9 и публикуется автономным EXE для win-x64. При первой сборке SDK загружает из NuGet среду выполнения, NetTopologySuite и K4os.Compression.LZ4. Версии пакетов записаны в [packages.lock.json](../src/maps/packages.lock.json). Для нативных утилит нужны MinGW-w64 с zlib и OpenMP, а также RoutingKit. Скрипт `tools/region.ps1 -Stage Tools` при отсутствии RoutingKit получает указанную в скрипте ревизию в `.local/RoutingKit`. В этой рабочей копии она уже есть.

```powershell
$env:PATH = "E:/msys64/mingw64/bin;$env:PATH"
./tools/build_exporter_engine.ps1 -Toolchain E:/msys64/mingw64
./src/exporter/build.ps1 -Test
./tools/test_engine.ps1 -Engine Exporter/engine/map_export.exe
```

Для изолированной проверки движка добавьте `-NoInstall`. Готовый движок окажется в `build/export_engine/dist/map_export`. При проверке экспорта с установкой навигатора рядом с этим каталогом нужен `template/GPS_VEC`. Тестировать другой EXE можно через `./tools/test_engine.ps1 -Engine <путь>`. Проверка создаёт два соседних фрагмента с общим узлом, проверяет три графа, перевод улиц, повторную установку, обработку ошибок и отмену. В PATH дочернего процесса остаётся только системная папка Windows. Для проверки через интерфейс запустите `./src/exporter/build.ps1 -Test -Pbf data/osm/monaco.osm.pbf -Output build/exporter_ui/monaco`.

Пересборка с `-ReuseNative` использует уже собранные C/C++ утилиты из `build/export_engine/native`. При установке скрипт заменяет каталог `Exporter/engine` целиком. Предыдущий движок остаётся в `build/export_engine/previous-*` до очистки. Установленные карты, переводы и шаблон хранятся отдельно.

## Карты

**Для изменений программы существующие карты пересобирать не нужно.** Собственные карты удобнее готовить через [экспортёр](../src/exporter/README.txt). Следующие команды нужны для полной пересборки общего атласа М5.

Имена файлов в `data/osm` соответствуют регионам. Для М5 нужны `moscow`, `moscow_oblast`, `ryazan`, `mordovia`, `penza`, `ulyanovsk` и `samara` с расширением `.osm.pbf`. Для границ Мордовии также нужен `nizhny_novgorod.osm.pbf`. Список источников, даты и SHA-256 приведены в [MAP-LICENSE.txt](../Vector/GPS_VEC/links/m5/MAP-LICENSE.txt). Монако используется для проверки экспорта.

```powershell
./tools/build_highway.ps1 -Stage All
./tools/build_vector.ps1 -Stage Data
./tools/build_vector.ps1 -Stage Atlas
```

1. `build_highway.ps1` готовит летние и зимние дороги, границы и региональные индексы в `build/m5/data`. Стадия `Graph` создаёт обе версии в отдельных каталогах. `Compress` сжимает их и записывает `seasons.bin`. Стадия `All` не тратит время на старый растровый атлас.
2. `Data` переносит подготовленные данные в GPS_VEC. При отсутствии промежуточного файла используется соответствующий файл установленного М5. Для двух городов берутся GPS1 и ADR1 из `tests/fixtures/maps`. Изменения в исходных данных применяйте полным набором, чтобы проекции дорог, названий и адресов совпадали.
3. `Atlas` собирает `tiles.bin`, `tiles.lbl` и `tiles.nam`. Отсутствующие или устаревшие файлы геометрии в `build/geometry` создаются из PBF. Для обновления только словаря доступна стадия `Names`.

### Связи регионов России

После сборки карт используйте [инструкцию по индексам переходов](Borders.md). Для [летнего и зимнего режимов](Seasons.md) обновите дороги и оба набора переходов. Команды сборки и проверок не требуют Python.

### Команды конвертера

Сценарии карт автоматически компилируют актуальный код C#. Для запуска отдельных команд из корня проекта можно собрать консольную программу отдельно. Укажите `-MapTool <путь к map_export.exe>`, если хотите использовать уже собранную программу в сценариях подготовки карт.

```powershell
$mapTool = ./tools/build_maps.ps1
& $mapTool --help
& $mapTool region_tiles --work build/check/geo data/osm/monaco.osm.pbf
& $mapTool street_names --out build/check/monaco.nam data/osm/monaco.osm.pbf
```

| Команды | Результат |
|---|---|
| `--config <JSON>` | Экспорт для интерфейса с подготовкой, проверкой и установкой новой карты |
| `region_graph`, `region_tiles`, `region_addresses` | Граф до сжатия, геометрия и адресный индекс ADR2 |
| `street_names` | Словарь переводов NAM1 |
| `highway_data`, `highway_boundaries`, `highway_addresses`, `vector_data` | Заголовки, границы, адреса и подготовка общей карты М5 |
| `region_header`, `link_header` | Карты MSK1 и связи между городами |
| `extract`, `tiles`, `addresses` | Старые городские карты GPS1 и адреса ADR1 для интеграционных тестов |
| `border_nodes scan`, `join`, `pick` | Сканирование исходных дорог, проверка общих узлов и отбор пограничных точек |
| `border_graph GAME CANDIDATES.tsv OUTPUT_DIR` | Привязка к MCZ2 и расчёт BDR1. С ключом `--ferries MANIFEST LINES.tsv` добавляются паромы BDR2. Для одного профиля в конце укажите `--mode 1`, `2` или `4` |
| `region_graph --no-winter` или `--winter` | Летняя сеть по умолчанию или зимняя сеть. В графах применяются ограничения транспорта и сезона |
| `road_tags MAP.bin OUTPUT.raw PBF...` | Метки платных и грунтовых дорог для road_options.exe |
| `transit MAP.bin OUTPUT.bin PBF...` | Линии общественного транспорта, [формат TRN1](Transit.md) |
| `season_scan MANIFEST.tsv MASKS.tsv` | Профили, которые меняются по сравнению с картами без сезонных фильтров |
| `border_graph GAME CANDIDATES.tsv OUTPUT_DIR --winter` | Зимние дороги и переходы. Для круглогодичных переправ добавьте `--ferries MANIFEST LINES.tsv` |
| `update_ways BASE.osm.pbf PATCH.osc OUTPUT.osm.pbf` | [Обновление линий А-290 для точного снимка](../data/patches/README.md) |
| `split INPUT.osm.pbf OUTPUT_FOLDER` | Две стадии чтения PBF, разбиение по дорожной сети с перекрытием и отчёт о фрагментах. Ключ `--plan` выводит план без записи |

Чтение PBF поддерживает обычные узлы, DenseNodes, блоки без сжатия, zlib и LZ4. Для `region_addresses --reuse` и `--repack` нужен кэш `.adrcache` версии AC02. В AC01 нет данных о совпадении адресов организаций с контурами зданий. Для создания нового кэша выполните команду без этих ключей. Экспорт из окна не зависит от кэша. Бинарные форматы PSP не изменились.

### Проверка адресов Москвы

По умолчанию `highway_addresses` собирает Москву и область из двух PBF в региональной проекции и затем переводит адреса в сетку М5. Это позволяет сохранить старую тестовую карту отдельно. Ключ `--moscow-index` принимает уже собранный региональный ADR2. С ключом `--from-pbf` используется сразу широкая сетка. Для повторной проверки индекса на снимках от 23.12.2026 выполните следующие команды с MinGW-w64 в PATH.

```powershell
$mapTool = ./tools/build_maps.ps1
& $mapTool highway_addresses --regions moscow --work build/moscow-fix/repeat --out build/moscow-fix/m5
./tools/test_moscow.ps1 -Sample -AddressIndex build/moscow-fix/repeat/moscow.bin
```

Для проверки используется региональный индекс. В комплект М5 подходит только файл `build/moscow-fix/m5/moscow/addresses.bin` после пересчёта координат. Стадия `Package` создаёт для штатного комплекта отдельное обновление с EBOOT и этим московским индексом из рабочей установки.

## Проверки и выпуск

### Публичный релиз без карт

После сборки навигатора (`-Stage App`) и [экспортёра](../src/exporter/README.md) запустите

```powershell
./tools/build_tools.ps1
./build/tools/GpsTools.exe package --only public
```

В `releases/v0.21` появятся `GPS-PSP-Vector-0.21.zip`, `GPS-Map-Exporter-Windows.zip` и `SHA256SUMS.txt` для этих двух архивов. Для публикации берите все три файла именно из этой папки. В корне `releases` может лежать одноимённый локальный ZIP с атласом М5.

Для этой команды не нужны выгрузки OSM, карты и расписания. Упаковщик берёт программу и публичные ресурсы по списку, сверяет их с шаблоном экспортёра и проверяет каждый файл после сжатия. При первой установке пользователь создаёт карту в экспортёре.

### Проверки и локальная сборка М5

```powershell
./tools/test.ps1
./tools/test_maps.ps1
./tools/test_journey.ps1
./tools/test_moscow.ps1 -Sample
./tools/test_highway.ps1
./tools/benchmark_vector.ps1 -PspDev G:/pspsdk_n
./tools/build_vector.ps1 -Stage Package
```

Для отдельной проверки `GpsTools.exe` без Python и GCC запустите `./tools/test_tools.ps1`. Ключ `-WithFreeType` добавляет проверку шрифтов и иконки. Если DLL уже есть в `build/tools`, эта проверка выполняется и без ключа.

Общий сценарий `./tools/test.ps1` собирает обе утилиты, проверяет `GpsTools.exe`, затем запускает тесты на C и C#, включая вызовы `VoicePack.exe`. Нужен GCC из MinGW-w64 в PATH. Бенчмарк запускает `.local/emu/PPSSPPWindows64.exe` на отдельной виртуальной карте памяти. По умолчанию достаточно векторной карты. Сравнение с RTA2 включается, если после `build_highway.ps1 -Stage Tools` и `-Stage Atlas` доступен растровый атлас, либо если он передан через `-Raster`. [Замеры](benchmarks/vector-render-021.csv) не заменяют проверку на PSP с настоящим GPS.

Стадия `Package` использует [список разрешённых файлов](../src/tools/Package.cs), проверяет публичный шаблон и сверяет SHA-256 каждого распакованного файла с исходником. После успешной упаковки обновляется `releases/SHA256SUMS.txt`. Содержимое локальной установки целиком публиковать нельзя, в ней могут быть личные записи.

## Очистка

```powershell
./tools/clean.ps1 -WhatIf
./tools/clean.ps1
```

Первая команда показывает список файлов и папок. Вторая убирает результаты сборок и тестов из известных подпапок `build`, включая временные карты памяти PPSSPP. Для сохранения собранных утилит и загруженной FreeType добавьте `-KeepTools`. Параметр `-IncludeMapCache` дополнительно удаляет подготовленные дороги, геометрию и кэш сопоставления пограничных узлов. Пересборка может занять много времени и потребует исходных PBF. Перед очисткой проверьте список с теми же параметрами и `-WhatIf`.

Скрипт сохраняет исходные PBF, установленные приложения, тестовые карты в `tests/fixtures`, локальные голоса и релизы. В `build` также хранятся отдельные архивы расписаний, материалы сравнения адресов и подготовленные наборы карт. Полное удаление `build` или всех игнорируемых Git файлов уничтожит эти материалы.
