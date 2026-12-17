# REA 7.2 + zword 0.2.3: пайплайн для прошивки YI M1

Статус на 2026-12-17: REA обновлён **6.5.0 → 7.2.0**, zword остаётся **0.2.3**.
Пайплайн собран и проверен на двух функциях прошивки и на строковом поиске.
Никакие данные не публиковались; GitHub-репозиторий камеры не менялся.

## Что лежит в каталоге

| Файл | Назначение |
|---|---|
| `build_carrier.py` | Собирает общий ELF32/ARM-носитель из `open-firmware/derived/trusted/{text,rodata,data}.decompressed`, проверяя `MANIFEST.json` |
| `pipeline.py` | CLI-обёртка: `env`, `build`, `analyze`, `xrefs`, `search`; кэш по SHA-256 носителя, отчёты, сырые доказательства |
| `evidence/` | Локальные результаты пилотного прогона (в `.gitignore`, не для публикации) |
| `REA_UPDATE_7.2_RU.md` (в корне workspace) | Отчёт об обновлении REA и проверке интеграций |

## Обновлённое окружение

| Компонент | Версия | Где |
|---|---|---|
| REA | 7.2.0 | `~/.nvm/versions/node/v24.24.0/bin/rea` |
| Node.js | 24.24.0 | `~/.nvm/versions/node/v24.24.0/bin/node` |
| Ghidra | 12.2 | `/opt/homebrew/Cellar/ghidra/12.2/libexec` |
| JDK | 25.0.5.1 | `/opt/homebrew/Cellar/openjdk@25/25.0.5.1/libexec/openjdk.jdk/Contents/Home` |
| zword | 0.2.3 | `/opt/homebrew/bin/zword` |

Пайплайн сам находит эти пути (nvm, Homebrew, `open-firmware` рядом с workspace).
Для ручного запуска REA без пайплайна нужно:

```sh
export PATH="$HOME/.nvm/versions/node/v24.24.0/bin:/opt/homebrew/opt/openjdk@25/bin:$PATH"
export GHIDRA_INSTALL_DIR=/opt/homebrew/Cellar/ghidra/12.2/libexec
export JAVA_HOME=/opt/homebrew/Cellar/openjdk@25/25.0.5.1/libexec/openjdk.jdk/Contents/Home
```

## Почему нужен отдельный ELF-носитель

Прошивка YI M1 восстановлена как сырые секции, а не исполняемый файл. Обоим
инструментам нужен ELF, но требования у них разные:

* **zword** требует подтверждённый режим ARM32 A32. Его даёт локальный
  ELF-mapping-символ `$a` в начале `.text`.
* **REA 7.2 (Ghidra)** принимает ARM только в узком «lane»:
  ELF32, little-endian, `ET_EXEC`, EABI5, `EF_ARM_ABI_FLOAT_HARD` и полная
  секция `.ARM.attributes` с `Tag_CPU_arch=v7` и `Tag_CPU_arch_profile='A'`.

`build_carrier.py` собирает один носитель для двух инструментов:

```
.text   @ 0x00002000   (A32, $a mapping symbol)
.rodata @ 0x0043f800
.data   @ 0xc09b0000
.ARM.attributes        (Tag_CPU_arch=v7, profile=A, VFPv3, hard-float)
e_flags = 0x05000400   (EABI5 | EF_ARM_ABI_FLOAT_HARD)
```

**Важная оговорка.** Объявление `armv7-A` + hard-float в `.ARM.attributes`
и флагах ELF — это входные данные для ограниченного Ghidra-lane REA, а не
доказательство того, что прошивка реально собрана под armhf. Носитель не
меняет ни одного байта самих секций; он лишь упаковывает их и добавляет
метаданные. Для zword атрибуты безвредны.

Контрольная сумма носителя пилотного прогона:
`d5d59e850f4488ddd517f885ad3ec30f6fc47abb707af675c6c8a9afe97de81e`
(10 498 368 байт).

## Быстрый старт

Из корня workspace (`yi-m1-field-monitor`):

```sh
python3 tools/rea-zword/pipeline.py env --json
python3 tools/rea-zword/pipeline.py build
python3 tools/rea-zword/pipeline.py analyze 0x154c44 0x162890 \
  --out tools/rea-zword/evidence/run-1
python3 tools/rea-zword/pipeline.py xrefs 0x8330e2 \
  --out tools/rea-zword/evidence/xrefs-1
python3 tools/rea-zword/pipeline.py search "set focus failed" \
  --out tools/rea-zword/evidence/search-1
```

По умолчанию используются:

* носитель — `/tmp/yi-m1-rea-zword/carrier.elf`;
* zword-store — `/tmp/yi-m1-rea-zword/zword-store` (создаётся с правами `0700`,
  иначе zword отказывается работать на macOS);
* результаты `analyze` — `/tmp/yi-m1-rea-zword/analysis`.

Носитель и store вынесены в `/tmp`, чтобы не тащить большие производные
артефакты в репозиторий. `analyze` автоматически собирает носитель, если его
нет, и копирует `carrier.meta.json` в каталог результатов.

### Что делает `analyze`

Для каждого адреса:

1. **REA:** `rea function <carrier> <addr> --provider ghidra --detail complete --json`
   (полный dossier: псевдокод, ассемблер, callers/callees, входящие ссылки,
   строки, ограничения, `evidence_id`).
2. **zword:** `decompile --assume-entry --detail full`,
   `callers --detail full`, `function-at --detail full`.
3. Сохраняет сырые JSON/текст, строит `REPORT.md` с обоими псевдокодами,
   списками вызывающих и «механическим сравнением» (пересечение callers и
   call-sites, размеры тела/графа, unknown-эффекты).
4. `run.json` фиксирует команды, длительности, коды возврата, версии, SHA
   носителя и cache-hits.

Кэш переиспользуется только если SHA-256 субъекта в сыром JSON совпадает с
текущим SHA носителя. Флаги:

* `--force-rea`, `--force-zword` — перезапустить соответствующий инструмент;
* `--no-rea`, `--no-zword` — оставить только один источник;
* `--zword-infer-entry` — не передавать `--assume-entry`, то есть позволить
  zword самому угадывать границу функции (по умолчанию адрес считается
  началом функции — так удобнее сравнивать с REA);
* `--rea-timeout` (по умолчанию 900 с), `--zword-timeout` (180 с);
* `--pseudocode-limit` — ограничение символов псевдокода в `REPORT.md`
  (полный текст всегда остаётся в сыром JSON).

REA на каждый вызов `function` поднимает Ghidra заново: в пилотном прогоне
`0x162890` занял **96,5 с**. Поэтому кэш важен; zword после прогрева индекса
работает за десятые доли секунды.

### Про `xrefs`

`xrefs` запускает `rea xrefs <carrier> <addr> --detail complete --json` и
`zword xrefs <carrier> <addr> --detail full` для адресов строк/данных,
сохраняет сырые JSON и строит отчёт с пересечением множеств адресов.
Полезно после `search`: например, строка `"set focus failed"` по адресу
`0x8330e2` имеет по REA один xref — `0x1628e8` (внутри `FUN_00162890`), а
zword для ARM32 не индексирует обращения через вычисляемый/глобальный
указатель и показывает 0. Это снова демонстрирует разницу моделей ссылок.
REA-вызов `xrefs` тоже занимает ~96–100 с; кэш работает по SHA носителя.

### Про `search`

* REA: `rea search <carrier> <pattern> --mode literal|regex --kind strings|procedures --json`.
  Для строк он возвращает адреса и значения, но не xrefs.
* zword: `find-string` для строк (literal/contains, без regex) и
  `find-function` для имён процедур.
* Семантика и полнота индексов различаются; отсутствие результата не является
  доказательством отсутствия строки/функции. Сырые JSON сохраняются.

Чтобы перейти от найденной строки к коду, запустите `xrefs` по её адресу
(или `rea xrefs` / `zword xrefs` напрямую), затем `analyze` по адресу
функции.

### Запуск в песочнице агента

REA запускает JVM и Ghidra как отдельные процессы. В DeepSeek Harness с
workspace-write песочницей `rea function` падает на проверке JDK
(`baseline_unavailable`) — это ограничение песочницы, а не REA. Запускайте
пайплайн с полным доступом к процессам/файлам (в DSH — `danger-full-access`).
Из обычного терминала вне песочницы ограничений нет.

## Результаты пилотного прогона

Команда:

```sh
python3 tools/rea-zword/pipeline.py analyze 0x154c44 0x162890 \
  --out tools/rea-zword/evidence/pilot --carrier /tmp/m1-rea-zword.elf
```

Полные отчёты — `evidence/pilot/0x154c44/REPORT.md` и
`evidence/pilot/0x162890/REPORT.md`.

| Наблюдение | `0x154c44` | `0x162890` |
|---|---|---|
| REA | `FUN_00154c44`, тело 188 байт, 47 инструкций, 54 строки псевдокода | `FUN_00162890`, тело 112 байт, 28 инструкций |
| REA callers | `0x155938`, `0x155a70` | нет |
| REA callees / строки | 7 callees | 8 callees, строка `"set focus failed"` |
| zword | `partial`, graph 15 блоков / 49 инструкций, unknowns=2 | `partial`, graph 7 блоков / 30 инструкций, unknowns=3 |
| zword callers | `0x150e38` (14 call-sites, показаны 8) | нет |
| zword function-at | кандидат `0x150e38..0x15fff8` (61 888 байт) | кандидат `0x1623dc..0x162e84` (2 728 байт) |

Что это показывает:

* **Call-sites совпадают там, где zword их не обрезал:** у `0x154c44` общие
  `0x155674, 0x1556d8, 0x155740, 0x1557a8, 0x155814, 0x155878, 0x15598c, 0x1559f4`;
  ещё 6 sites есть только у REA, потому что zword выводит максимум 8 call-sites
  на caller и помечает усечение.
* **Границы функций различаются:** zword считает вызывающим «большую» функцию
  `0x150e38..0x15fff8`, REA — две конкретные `0x155938` и `0x155a70`. Это
  различие моделей границ, а не ошибка одного из инструментов.
* **`0x162890` — хорошая проверка ветвления:** оба инструмента видят ветку по
  `r4` (0/1, 2, иначе ошибка), вызов с кодом `1000` (`0x3e8`) и строку
  `"set focus failed"`; у zword часть эффектов остаётся `__opaque`, поэтому его
  псевдокод помечен `partial`.

Проверка `xrefs` по адресу строки `0x8330e2`:

```sh
python3 tools/rea-zword/pipeline.py xrefs 0x8330e2 \
  --out tools/rea-zword/evidence/xrefs-pilot --carrier /tmp/m1-rea-zword.elf
```

REA: один xref `0x1628e8` (внутри `FUN_00162890`). zword: `total 0`,
`data_references_total 0` (ARM32-модель данных не индексирует этот случай).
Сырой REA-результат для пилотного `xrefs` был получен отдельным запуском
`rea xrefs ... --detail complete --json` и положен в кэш; zword-часть и отчёт
сгенерированы пайплайном.

Поиск строки:

```sh
python3 tools/rea-zword/pipeline.py search "set focus failed" \
  --out tools/rea-zword/evidence/search-pilot
```

Оба инструмента нашли строку по адресу `0x8330e2`. REA вернул 1 совпадение;
zword — `total: 1`, но `references: 0` (его ARM32-индекс не видит обращение к
строке через вычисляемый/глобальный указатель). Это наглядный пример, почему
результаты zword по ссылкам нужно проверять вторым инструментом и наоборот.

## Ограничения и правила безопасности

* Только статический анализ; прошивка и код не исполнялись.
* zword: индекс неполный (в первом проходе — 2457 функций и ~4,2 МБ
  недостижимого кода), аргументы и границы выведены, ARM32-scalar эффекты
  местами `__opaque`. Его `partial` — не ошибка запуска.
* REA: Ghidra ARM lane ограничен armv7-A/hard-float; носитель объявляет это
  через `.ARM.attributes`. Нельзя делать из этого вывод о реальном ABI
  прошивки без независимого подтверждения.
* REA и zword не эквивалентны по модели границ и ссылкам; расхождение —
  материал для проверки, а не готовый вывод.
* `tools/rea-zword/evidence/`, `open-firmware/derived/`, `open-firmware/evidence/`,
  бинарные носители и прошивка не предназначены для публикации. Ничего не
  коммитилось и не отправлялось в GitHub.
* Для `open-firmware` запись в этот репозиторий из текущей песочницы запрещена;
  пайплайн пишет только в workspace, `/tmp` и в явно указанный `--out`.

## Что делать дальше

1. Прогнать `analyze` по уже известным адресам камеры (`0x154c44`, `0x155f88`,
   `0x1562a0`, `0x156378`, `0x162890`, `0x393d24`) и свести таблицу различий
   REA/zword в отдельный отчёт исследования.
2. Проверять кандидаты из `search` через `xrefs`, а затем `analyze` по
   содержащей функции; для строк, которые zword не видит, опираться на REA и
   перепроверять байты инструкций.
3. Если понадобится перенести пайплайн в `open-firmware/tools/`, это нужно
   делать отдельным согласованным шагом: текущая песочница туда не пишет.
