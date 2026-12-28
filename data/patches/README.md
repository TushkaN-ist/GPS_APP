# Обновление дорог А-290

`crimea-a290-193770613.osc` содержит четыре линии из
[правки OpenStreetMap № 193770613](https://www.openstreetmap.org/changeset/193770613)
от 25 декабря 2026 года, 09:07 UTC.
[Исходный osmChange](https://api.openstreetmap.org/api/0.6/changeset/193770613/download)
содержит также изменения отношений и удаление узлов. Для графа дорог
оставлены только линии, их теги, версии и упорядоченные ссылки на узлы.
Данные об авторах правок в файл не включены.

| Объект | Версия | Действие |
|---|---:|---|
| [646231510](https://www.openstreetmap.org/way/646231510/history/27) | 27 | Замена |
| [768609302](https://www.openstreetmap.org/way/768609302/history/26) | 26 | Замена |
| [1102740355](https://www.openstreetmap.org/way/1102740355/history/13) | 13 | Замена |
| [1597414405](https://www.openstreetmap.org/way/1597414405/history/1) | 1 | Добавление |

Все 47 узлов уже присутствуют в
[исходной выгрузке от 17 декабря 2026 года](https://download.openstreetmap.fr/extracts/europe/ukraine/crimea.osm.pbf).
Адрес выгрузки со временем обновляется. Программа проверяет оба файла до записи.

| Файл | SHA-256 |
|---|---|
| `crimea-full.osm.pbf` | `e0680e820c747819147eaf8088e019e1b7c4317cf0ed85fa510bd1cacd5dc2fb` |
| `crimea-a290-193770613.osc` в UTF-8 с LF | `cc77e695367fbd79c5eca5ea1bac20217572fd529c862de7e2094c02c9dbe0ac` |

Из корня проекта в PowerShell 7.2 или новее можно собрать три профиля
маршрутизации в `build/ferries/crimea`.

```powershell
./tools/build_crimea_roads.ps1
```

Для отдельной подготовки PBF служит команда

```powershell
./Exporter/engine/map_export.exe update_ways data/osm/russia/crimea-full.osm.pbf data/patches/crimea-a290-193770613.osc build/ferries/crimea/crimea-a290.osm.pbf
```

Подготовленный PBF предназначен для локальной сборки маршрутизации.
Он сохраняет дату базового снимка, координаты и теги узлов, остальные
линии и исходные отношения. В нём нет истории редактирования.
Проезд по маршруту зависит от фактических ограничений на месте.

© [Участники OpenStreetMap](https://www.openstreetmap.org/copyright).
Исходные и производные данные распространяются на условиях
[Open Database License 1.0](https://opendatacommons.org/licenses/odbl/1-0/).
