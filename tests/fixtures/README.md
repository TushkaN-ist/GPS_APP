# Данные интеграционных тестов

Здесь хранятся только карты и сведения об источниках. Файлы EBOOT, голоса и настройки для тестов не нужны.

| Папка | Для чего используется |
|---|---|
| `maps/tolyatti` | GPS1 и ADR1 для тестов графа, поиска, подсказок, восстановления после сна и конвертации М5 |
| `maps/syzran` | Второй GPS1 и ADR1 для межгородского маршрута и конвертации М5 |
| `maps/moscow` | MSK1, региональные тайлы, графы и адреса для проверок переключения карт и поиска в Московской области |
| `links/samara` | Общий граф двух городов с автоматической подгрузкой детальных растров |

Актуальные карты М5 проверяются отдельно через `tools/test_highway.ps1`. Копирование в эту папку WLD1 из GPS_VEC изменит формат тестовых данных и не позволит проверить старые карты.

## Как восстановить данные из PBF

Команды выполняются из корня проекта в среде из [инструкции по сборке](../../docs/BUILD.md). Для точного совпадения адресов и маршрутов нужны те же снимки OSM. Дата, источник и контрольная сумма указаны в `MAP-LICENSE.txt` каждой карты. Следующие команды заменяют только соответствующие тестовые карты.

```powershell
$mapTool = ./tools/build_maps.ps1
$pbf = 'data/osm/samara.osm.pbf'
$source = 'https://download.openstreetmap.fr/extracts/russia/volga_federal_district/samara_oblast-latest.osm.pbf'
$maps = 'tests/fixtures/maps'
& $mapTool extract $pbf --source $source --out build/tolyatti
& $mapTool tiles --input build/tolyatti --out "$maps/tolyatti"
& $mapTool addresses $pbf --map "$maps/tolyatti/map.bin" --out "$maps/tolyatti/addresses.bin"
& $mapTool extract $pbf --source $source --city 'Сызрань' --center 53.15538 48.47412 --demo 53.167 48.455 53.149 48.46 --out build/syzran
& $mapTool tiles --input build/syzran --out "$maps/syzran"
& $mapTool addresses $pbf --map "$maps/syzran/map.bin" --boundary 1345143 --out "$maps/syzran/addresses.bin"
./tools/region.ps1 -Stage All
./tools/build_link.ps1 -SkipTools
```

Региональная сборка берёт `moscow.osm.pbf` и `moscow_oblast.osm.pbf` из `data/osm`. Ключ `-SkipTools` использует утилиты, уже скомпилированные на предыдущем шаге.
