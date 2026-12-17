# Независимый аудит исследовательских утверждений о YI M1

Дата: 16 октября 2026. Область: новые исследования dual-core/MPU, сенсора/DCG/RAW, аудио, объектива, shading/distortion, EXIF/MakerNote/HDMI. Анализ только файлов; камера не подключалась и прошивка не выполнялась. Исходные исследовательские документы и скрипты не изменялись.

## Итог

Есть реальный прогресс в локализации функций, восстановлении таблицы разделов и понимании структуры сохраняемых файлов. Однако новые спецификации нельзя считать достоверным техническим основанием для открытой прошивки или аппаратных экспериментов. Найдены как неверные интерпретации реального ARM-кода, так и физические параметры, выведенные из спорного, структурно подозрительного распакованного `.rodata`. Особенно существенно: «доказанный DCG/HCG при ISO 400» и «I2C slave 0x34» зависят от выбора модели LZSS-декодирования; «счётчик затвора» на деле опирается на сравнение со строкой `XXXX CORPORATION`; «параметры каналов и битности AAC» — на поля геометрии видео. Это системная проблема цепочки доказательств, а не единичные опечатки.

Сформулированные ниже опровержения кода устойчивы к двум моделям распаковки: все 23 выбранных диапазона `.text` побайтово одинаковы в существующем проектном дампе и независимой последовательной модели. При этом две модели `.rodata` существенно различаются. Последовательная модель не объявляется исполнением аппаратного декодера; до проверки его семантики исследовательские таблицы из расходящихся байтов должны считаться спорными.

## Воспроизводимость и ограничения

Выполнить из корня проекта:

```sh
python3 agent-tasks/audit-2026-10-16/claims_reproduce.py
```

Скрипт читает оригинальные файлы и пишет результаты в эту папку. Использованы Python 3, Capstone 5.0.7, ExifTool, ffprobe. Основные доказательства:

- [claims_data.json](<agent-tasks/audit-2026-10-16/claims_data.json>): SHA-256 входов, диапазоны и различия моделей, таблицы ISO, сырые записи PTBL/secinfo, независимый разбор TIFF/DNG с точными файловыми смещениями и байтами.
- [claims_disassembly.txt](<agent-tasks/audit-2026-10-16/claims_disassembly.txt>): ARM little-endian, VMA и соответствующие смещения в распакованном `.text`; остановки декодера данных отмечаются `.byte`. Дизассемблирование пула литералов само по себе не объявляется кодом.
- [claims_exiftool.txt](<agent-tasks/audit-2026-10-16/claims_exiftool.txt>): независимая проверка двух реальных DNG.
- [claims_ffprobe.json](<agent-tasks/audit-2026-10-16/claims_ffprobe.json>): реальные параметры `P7240004.MP4`.
- [claims_report_inventory.txt](<agent-tasks/audit-2026-10-16/claims_report_inventory.txt>): оглавления и центральные утверждения исходных исследовательских отчётов; это инвентарь покрытия, не доказательство их корректности.

Оригинальный обновляющий файл `research/YI-M1-firmware-3.2-int/3.2-int/firmware.bin`: 11 704 832 байта, SHA-256 `360dc207fcbd5596b2fbdc63056996ea97fe2a823f289ac1fe6469ebb4bd61b2`. В ряде новых документов указан другой `18608ea8...85c0`; эти тексты не привязаны корректно к исследованному локальному оригиналу. Распакованные оригинальные `.text/.rodata`: `b1502556...93516` / `c65923bd...33c1e`; независимые sequential-модели: `984fabaa...65a05` / `e438b4fc...9bd51`. Полные значения и размеры сохранены в JSON. Механизм различий исследует отдельный `REPACK_BOOT_AUDIT.md`; здесь важны последствия для утверждений.

Пути в указаниях `файл:строка` ниже относительны к корню проекта; диапазоны означают проверенный участок, не исчерпывающее доказательство отсутствия функции во всей прошивке. Эта часть аудита выполнена Capstone и локальными байтовыми парсерами; её результаты не являются записями REA MCP Evidence. Отдельный REA-анализ основного аудитора не подменяет эти исходные байты.

## 1. DCG/HCG: физический вывод зависит от спорной модели распаковки

**Источник:** [agent-tasks/SENSOR_PIPELINE_DCG_WIFI_AUTOSTART_SPEC.md:87](<agent-tasks/SENSOR_PIPELINE_DCG_WIFI_AUTOSTART_SPEC.md:87>), `:97`, `:107`, `:109`.

Документ считает старшее слово каждого ISO-дескриптора аппаратными флагами: `ISO 400 = 0x01000005`, бит 24 якобы включает HCG, ёмкость floating diffusion меняется 25→6 fF, шум 2.5→1.2 электрона, выше ISO 3200 включается цифровое усиление.

**Наблюдение:** `.rodata` VMA `0x005313CC`, файловое смещение `0x000F1BCC`, шаг 8 байт. В последовательной модели первые слова всех 12 записей равны:

```
ISO AUTO 0; ISO64 2; ISO100 3; ISO125 0x0c; ISO200 4;
ISO400 5; ISO800 6; ISO1600 7; ISO3200 8; ISO6400 9;
ISO12800 0x1f; ISO25600 0x24.
```

Указатели и строки соответствуют друг другу в обеих моделях, но старшие «флаги» исчезают. Для ISO400 VMA `0x5313F4` проектный дамп даёт `05 00 00 01`, последовательная модель `05 00 00 00`. Это именно байт, из которого построена вся теория HCG. Никакой трассы от бита 24 к регистру FDG, измерения read noise, паспортной схемы сенсора или инженерной калибровки в документе нет.

**Вердикт:** доказательство DCG несостоятельно. Реальная таблица строк ISO найдена; физические выводы про HCG, шум, ёмкость и границу цифрового усиления не подтверждены. Даже если сама матрица поддерживает DCG, это не делает данный вывод правильным. Дальше нужны независимый декодер, чтение реальных регистров/официальный sensor register map, либо photon-transfer/read-noise измерения по RAW на серии ISO.

## 2. Адрес I2C сенсора 0x34 получен из расходящегося байта

**Источник:** [SENSOR_PIPELINE_DCG_WIFI_AUTOSTART_SPEC.md:66](<agent-tasks/SENSOR_PIPELINE_DCG_WIFI_AUTOSTART_SPEC.md:66>) (раздел 2).

**Наблюдение:** первые 12 байт `.rodata` VMA `0x8715D0`, offset `0x431DD0`:

```
проектный:    a8 01 00 34 00 00 21 01 01 00 2c 02
sequential:  a8 01 00 00 00 00 21 01 01 00 2c 02
```

Слово «slave=0x34» появляется только в старом декодировании. Не показана функция, которая извлекает это поле и передаёт его аппаратному I2C. Утверждение «16-bit big-endian register address» также не вытекает из того, что первые два байта здесь `a8 01`. Имена регистра и шины требуют разбора потребителя таблицы.

**Вердикт:** адрес 0x34, направление 0x35 и структура 12-byte I2C-record не доказаны приведённой таблицей. Дополнительно в документе смешаны 7-битный адрес и 8-битный адресный байт R/W — формат должен быть явно указан даже после нахождения реального адреса.

## 3. RAW: реальные файлы прямо противоречат новой спецификации

**Источники:** [IMAGE_AND_VIDEO_STORAGE_FORMAT_SPEC.md:77](<agent-tasks/IMAGE_AND_VIDEO_STORAGE_FORMAT_SPEC.md:77>), `:80`, `:87`, `:121`; [RAW_DNG_I2S_AUDIO_BATTERY_ADC_SPEC.md:50](<agent-tasks/RAW_DNG_I2S_AUDIO_BATTERY_ADC_SPEC.md:50>).

Проверены `research/P7070474.DNG` и `research/P7060630.DNG`. Независимый TIFF-walker и ExifTool согласуются:

| Параметр | Новая спецификация | Оба реальных DNG |
|---|---:|---:|
| RAW ImageWidth × ImageHeight | 5184 × 3888 | **5200 × 3902** |
| BlackLevel | 128 × 4 | **256 × 4** |
| DNGBackwardVersion | 1.1.0.0 | **1.4.0.0** |
| StripByteCounts | 30 233 088 | **30 435 600** |
| BitsPerSample | 12 | 12 |
| WhiteLevel | 4095 | 4095 |
| Bayer CFA | RGGB | RGGB |
| Compression | 1, несжатый | 1, несжатый |

Точные байты одинаково расположены в двух файлах: SubIFD `0x3B2`; ширина data offset `0x3C8 = 50 14 00 00` (5200), высота `0x3D4 = 3e 0f 00 00` (3902), BlackLevel RATIONAL массив `0x500` с четырьмя `256/1`, WhiteLevel `0x494 = ff 0f 00 00`, StripByteCounts `0x428 = 10 69 d0 01`, DNGBackwardVersion `0x11A = 01 04 00 00`. Полезный RAW объём сходится: `5200*3902*12/8 = 30435600`. Стрип начинается `0x16D300 = 1495808`.

**Вердикт:** 12-битное несжатое RGGB хранение подтверждено для двух образцов; параметры геометрии, чёрного и минимальной версии декодера в новой спецификации неверны для них. Нельзя подменять geometry готового JPEG 5184×3888 геометрией сохранённого RAW. BitsPerSample и WhiteLevel описывают файл; они сами по себе не доказывают физическую разрядность АЦП во всех режимах/ISO.

Дополнительно «шаблон IFD в .rodata 0x532F00 — 12-байтовые записи» (`RAW_DNG...:45`) смешивает **дисковый** TIFF-формат с **внутренней** таблицей: последовательная модель показывает теги 0x0116, 0x0117, 0xC612, 0xC613, 0xC614 с шагом **16** байт (`0x532F00,10,20,30,40`). Наличие тегов полезно, но их внутреннее представление нельзя объявлять готовым дисковым IFD.

## 4. Аудио AAC/LPCM: поля видеоразмера выданы за channels/bit-depth

**Источник:** [RAW_DNG_I2S_AUDIO_BATTERY_ADC_SPEC.md:93](<agent-tasks/RAW_DNG_I2S_AUDIO_BATTERY_ADC_SPEC.md:93>) (раздел 2.3).

Документ называет `[r5+0x78]` числом каналов, `[r5+0x7A]` битностью, `[r5+0x7C]` кодеком AAC=3/LPCM=4, и предлагает переключение значения на 4.

**Наблюдение:** код по VMA `0x337BD4`, offset `0x335BD4`, действительно читает два halfword. Но в той же функции:

```
0x337c4c: 05 0d 51 e3  cmp r1,#0x140   ; 320
0x337c54: f0 00 50 e3  cmp r0,#0xf0    ; 240
...
0x337c78: 2d 0e 51 e3  cmp r1,#0x2d0  ; 720
0x337c80: 1e 0e 50 e3  cmp r0,#0x1e0  ; 480
```

Чтения `0x337C30/34` берут **те же** offsets `0x78/7A`; далее идут 176×144, 160×120, 640×320 и другие геометрии. Константа 48000 рядом сама по себе не превращает ширину/высоту в каналы/битность. Это уверенное опровержение предложенной структуры, а не заявление, что LPCM вообще отсутствует в прошивке.

**Вердикт:** переписывать поле `+0x7C` как переключатель AAC→LPCM нельзя на основании этого анализа. Реальный `P7240004.MP4` подтверждает AAC-LC, 48000 Hz, stereo, около 126.4 kbps. Он не подтверждает аналоговый 16-битный АЦП; ffprobe для AAC выводит `bits_per_sample=0`, `sample_fmt=fltp` — свойства декодированного представления, не аппаратного захвата.

Подтверждение по I2S ограничено: `0x283CD8: ldr r1,[pc,#0x144]` читает литерал `0x283E24 = 0x301B0000`; `lsr r0,#2; str r0,[r1]` действительно пишет этот MMIO. Однако названия всех регистров, шесть «микрофонных DMA-буферов» `0xC14CB007..147`, wind cutoff=150 Hz, шаг gain=1 dB и точный срок overrun=15–20 минут требуют отдельных доказательств. Наличие адреса периферии их не устанавливает.

## 5. Профиль H.264 в реальном образце — Constrained Baseline

**Источник:** [IMAGE_AND_VIDEO_STORAGE_FORMAT_SPEC.md:15](<agent-tasks/IMAGE_AND_VIDEO_STORAGE_FORMAT_SPEC.md:15>) — универсальное утверждение High Profile.

[claims_ffprobe.json](<agent-tasks/audit-2026-10-16/claims_ffprobe.json>): `P7240004.MP4` содержит H.264 **Constrained Baseline**, 1920×1080, 30000/1001 fps, yuvj420p, ~15.512 Mbps. Следовательно, High Profile не является универсальным свойством камеры. Другие режимы могут давать иные профили; один файл не доказывает их отсутствие. Это отдельный пример, почему нужно проверять реальные медиа, уже имеющиеся в проекте.

## 6. «Shutter Count Copier» на деле сравнивает строку

**Источник:** [MAKERNOTE_EXIF_SHUTTERCOUNT_HDMI_SPEC.md:48](<agent-tasks/MAKERNOTE_EXIF_SHUTTERCOUNT_HDMI_SPEC.md:48>), `:51`, `:54`, `:73`, `:83`, `:87`.

Документ утверждает, что `0xBC860..86C` копирует 4-byte shutter count из `0xC09B4E48` в MakerNote +0x64.

**Наблюдение:** ARM PC=VMA+8. Поэтому:

```
0x0bc860 80 10 9f e5   ldr r1,[pc,#0x80]
literal address = 0xBC860+8+0x80 = 0xBC8E8
literal bytes   = 9f 32 53 00 -> 0x0053329F
.rodata string  = "XXXX CORPORATION\0"
0x0bc86c 5d 6a 09 eb   bl 0x3171e8
0x3171e8 mov r7,lr; bl 0x1902d0; cmp r0,#0; mov pc,r7
```

`0x1902D0` сравнивает байты двух источников, возвращая разность при несовпадении; вызывающий wrapper сохраняет флаги сравнения с нулём. Это сравнение строк/байтов, не memcpy. Источник `0xC09B4E48` не загружается данным `LDR` ни в одной модели декодирования.

**Вердикт:** этот «доказанный» счётчик затвора и всё построенное на нём утверждение, что silent-патч сохраняет счётчик/ресурс, нужно отозвать. Это не исключает существования настоящего счётчика где-то ещё: его надо найти по реальным операциям изменения, сохранения и экспорта.

## 7. MakerNote ASDK00 и «полная карта полей» не установлены

**Источник:** [MAKERNOTE_EXIF_SHUTTERCOUNT_HDMI_SPEC.md:13](<agent-tasks/MAKERNOTE_EXIF_SHUTTERCOUNT_HDMI_SPEC.md:13>), `:60`, `:71`, `:72`, `:74`, `:176`.

`ASDK00\0\0` действительно существует в `.text` VMA `0xBC8B8`. Но реальный MakerNote в обоих DNG начинается по файловому offset `0x8A4` с **`59 49 20 20 20 20 20 00 49 49`**, то есть `YI     \0II`, длина тега 13494. Наличие второй сигнатуры в программе не делает её актуальным форматом каждого изображения.

На `0xBFB98`/`0xBFBD0` действительно есть записи в поля +0x40/+0x58, но они собираются из массива байтов результата `0x2F4B54`, с вызовами `0x2F56D4/0x2F507C`. Не показана цепочка от Channel9/7 ADC к этим полям. На `0xBFBF8` вызывается `0x3D34F4`; она **сама задаёт r2=4** и вызывает `0x18FFFC`. Это не заявленное копирование 32-byte ASCII модели объектива с длиновым ограничением. На `0xBFC00` уже формируется соседнее поле +0x70.

**Вердикт:** сама подсистема метаданных найдена. Семантика и форматы большинства перечисленных полей остаются неизвестными/ошибочными. `+0x64=shutter count`, `+0x40=temperature`, `+0x58=battery`, `+0x68=char[32] lens model` в доказанную карту не входят.

## 8. ARM926/MPU: собственный код противоречит названию ядра

**Источники:** [FULL_FIRMWARE_MAP.md:5](<agent-tasks/FULL_FIRMWARE_MAP.md:5>), [SUPERRES_WIFICMD_GATT_PANIC_SPEC.md:247](<agent-tasks/SUPERRES_WIFICMD_GATT_PANIC_SPEC.md:247>), [SOFTWARE_DEEP_DIVE_DUALCORE_AND_ESTEG.md:75](<agent-tasks/SOFTWARE_DEEP_DIVE_DUALCORE_AND_ESTEG.md:75>).

В штатном `.text` `0x2420..24C0`, file offsets `0x420..4C0`, действительно настраиваются CP15 `c6,c0..c7`, а `c5,c0,2` и `c5,c0,3` отдельно задают права data/instruction. Это соответствует программной модели MPU ARM946E-S. У ARM926EJ-S — MMU, регистр c6 имеет назначение fault address, и используются таблицы трансляций.

Официальные первичные источники:

- [ARM946E-S DDI 0201D](https://documentation-service.arm.com/static/5e8e3ee588295d1e18d3aa82), §2.3.8–2.3.9, печатные стр. 2-17..2-21: отдельные instruction/data permissions, восемь region registers.
- [ARM926EJ-S DDI 0198E](https://documentation-service.arm.com/static/5e8e3d1088295d1e18d3a9b2), §3.1/3.1.3: ARMv5 MMU, two-level page tables, назначение CP15.

**Вердикт:** утверждать одновременно «точно ARM926EJ-S» и «MPU вместо MMU» некорректно. Статически наблюдается ARM946-compatible MPU programming. Точное ядро/ревизию и исполняемую стартовую ветку нужно подтвердить CP15 ID, трассой загрузки или документацией SoC. Строки IPL `ARM926_1`, `ARM926_2`, `ARM9` подтверждают имена образов/ID, не физическую топологию и симметрию ядер.

## 9. Размеры MPU-регионов расшифрованы неверно

**Источник:** [SUPERRES_WIFICMD_GATT_PANIC_SPEC.md:250](<agent-tasks/SUPERRES_WIFICMD_GATT_PANIC_SPEC.md:250>)–`:261`.

По ARM946 TRM region bits[5:1] задают exponent; размер = `2^(field+1)`. Поэтому действительные записываемые константы значат:

| Значение CP15 c6 | Реальное значение по совместимой MPU-модели | В отчёте |
|---|---|---|
| 0x0000003F | base0, 4 GiB | верно |
| 0x00000037 | base0, **256 MiB** | 2 GiB |
| 0x4000003B | base0x40000000, **1 GiB** | 256 MiB |
| 0x8000003B | base0x80000000, **1 GiB** | 256 MiB |
| 0xC000003B | base0xC0000000, **1 GiB** | 256 MiB |
| 0x00000017 | base0, **4 KiB** | MMIO base0x30000000 |

Это не физический объём DRAM. MPU coverage может покрывать нераспаянные адреса/алиасы/периферию. Нельзя из этого получить «ровно 256 MB DDR3» или аппаратный потолок пяти RAW-кадров.

## 10. «Без XN ⇒ гарантированно исполняемая память» — неверная гарантия

**Источник:** [SOFTWARE_DEEP_DIVE_DUALCORE_AND_ESTEG.md:76](<agent-tasks/SOFTWARE_DEEP_DIVE_DUALCORE_AND_ESTEG.md:76>).

Отсутствие ARMv6 XN не отменяет отдельные instruction access permissions старого MPU, external abort, адресный декодер, CPU mode, cache coherency и ARM/Thumb alignment. Выше показаны реальные записи **обоих** permission registers. TRM ARM946 §2.3.8 и §4.2 допускает Prefetch Abort при нарушении instruction permissions.

**Вердикт:** адрес 0x5F439C00 нельзя объявлять гарантированно исполняемым, Fast SRAM, либо alias 0xC1439C00 без доказательств SoC mapping и текущего состояния MPU. Отсутствие штатного перехода на него в проверенном ESTEG-wrapper подтверждается; теоретическая исполняемость не создаёт загрузчик.

## 11. Core2: перепутаны разделы PTBL и единицы

**Источник:** [CORE2_SUBCPU_AND_LIVEVIEW_NETWORK_SPEC.md:20](<agent-tasks/CORE2_SUBCPU_AND_LIVEVIEW_NETWORK_SPEC.md:20>)–`:28`.

**Исправление собственного аудита, 2026-10-17:** прежний разбор ошибочно использовал шаг 28 байт. Повторная проверка исходных байтов и IPL устанавливает 24 байта / 6 слов на запись. Исправлены скрипт, JSON и смещения ниже; прежние версии сохранены в `open-firmware/evidence/errata-before-2026-10-17/`. Подробная воспроизводимая проверка: `open-firmware/research/container_sections.md`.

Некомпрессированная PTBL надёжнее спорного `.rodata`. Header=12 bytes, 13 records по24 bytes. В `claims_data.json` сохранены все исходные слова:

- record4, offset **0x6C**: ID **0x10000102**, start **0x7600**, size0x1000.
- record5, offset **0x84**: ID **0x10000103**, start **0x8600**, size0x1000.

В отчёте ID10000103 ошибочно привязан к7600 и offset70. IPL string-ID table связывает10000102 с `ARM926_2`,10000103 с `ARM9` — это разные идентификаторы. Поля PTBL согласуются с 512-byte единицами известных расположений `.data0`; 0x1000 тогда равно2 MiB, а не8 MiB. Сам PTBL не описывает внутреннюю физическую NAND page geometry; умножение на2048 в отчёте не обосновано.

Некомпрессированная `.secinfo` подтверждает `.xc_subcpu` VMA **0xDFC90000**, size **0x300000** (3 MiB). Но в `APEX_EXPOSURE_THERMAL_BURST_PAYLOADS_SPEC.md` RAM-budget назначает этот адрес `.lens_cpu`, а `.xc_subcpu` получает0xDFF90000/64KB: это перестановка имён. Реальные secinfo: `.subcpu_OEM`=0xDF590000/4MiB; `.lens_cpu`=0xDF990000/3MiB; `.xc_subcpu`=0xDFC90000/3MiB; `.media_init_data`=0xDFF90000/64KiB.

**Вердикт:** наличие отдельных образов и RAM-областей доказано. Точные функции Core2, H.264 ownership, reset/vector/mailbox semantics 0x300A8/9/A000 и симметрия двух ARM926 из этих строк/литералов не следуют.

## 12. Объектив: найден getter, но таблицы имён и endian противоречат коду

**Источники:** [LENS_FOCUS_AUDIO_CALIBRATION_STA_SPEC.md:13](<agent-tasks/LENS_FOCUS_AUDIO_CALIBRATION_STA_SPEC.md:13>), раздел1.3; `ADVANCED_FRONTIERS_CDAF_LENS_APEX_ESHUTTER.md` §2.1–2.2; [LENS_SPI_SHADING_DISTORTION_ROLLING_SHUTTER_SPEC.md:64](<agent-tasks/LENS_SPI_SHADING_DISTORTION_ROLLING_SHUTTER_SPEC.md:64>).

Сильный положительный результат: `0x3C2EB4..2EE0` читает `[ctx+5]` как старший байт и `[ctx+4]` как младший, соединяя через `low + (high<<8)`. Это **little-endian** 16-bit поле. Условия state3/5 видны. Положение/физическое направление, units и истинный optical encoder против open-loop state сами эти инструкции не устанавливают.

Другая функция **0x3C54E8** в одном отчёте названа `mFTS_DriveZoom`, в двух других — `mFTS_GetFocusPosition`. В коде она сравнивает поля +4/+5 и +6/+7 с sentinels, может вернуть1 и вызывает0x3C4F10; это **не** простой getter, который приведён по0x3C2EB4. Символические имена нельзя присваивать разным адресам как доказанные без экспорта/семантики вызовов.

«Микрошаговый фокус» `0x3D8D58/84` ([DEEP_SYSTEM_ARCH_DIRECTIONS_01_05.md:72](<agent-tasks/DEEP_SYSTEM_ARCH_DIRECTIONS_01_05.md:72>)–`:81`) тоже неверно описан: unsigned conditions пропускают enum **1,2,6,7,15,23**, а не линейные шаги1..4 либо4,8,16. `0x3D8D84` вызывает валидатор, пишет `[r4+0x148]` и возвращает; **SPI-вызова0x2FE4CC внутри этой процедуры нет**. Найден setter поля, но управление мотором по этому адресу не доказано.

## 13. Pinout, distortion, shading: реальные фрагменты существенно уже заявлений

**Источник:** [LENS_SPI_SHADING_DISTORTION_ROLLING_SHUTTER_SPEC.md:13](<agent-tasks/LENS_SPI_SHADING_DISTORTION_ROLLING_SHUTTER_SPEC.md:13>), `:87`, `:113`, `:175`–`:176`.

Подтверждается диагностический словарь LSDET/LSRST/LSB2L/LSL2B/LSCK и т.д. Он не устанавливает порядок **физических** контактов1..11, уровни3.3/5V и землю11. Нужны схемы/прослеживание платы/измерение; порядок строк в программе — не распиновка байонета. Особенно опасно выдавать выдуманную нумерацию питания за `[статически]`.

Подтверждается цикл **23 записей** при0x231F68..FB8, dest `[r7+0x998+i*4]`, и строка `Invalid distortion table (H)`. Это полезная локализация численного построения таблицы коррекции. Но:

- `0x231F80` — вызов numeric helper0x18D35C, его смысл «polynomial interpolation» не установлен одной BL.
- `0x231FAC: 98 09 85 e5` — обычный **STR**, а не saturation instruction, вопреки mitigation:176.
- `0x232014` пишет `[r7+0x994]`, не доказанный MMIO latch.
- 2048-pixel clipping, barrel distortion15%, >1.2A lens current, automatic fallback2MHz — численные гипотезы без источника, измерений или трассы.

Положительно: пары literal MMIO/диагностических имён действительно локализуют ISP блоки. `0x26A194 = 0x30114834`, рядом `PRE_TOP SHUSA_EXT`; далее RGBIIR/IGAMMA/YCMAT/GAMMA TABLE. Это словарь регистров/блоков, но не полная спецификация коэффициентов, форматов и latched update.

## 14. Rolling shutter 33/65 ms не измерен; расчёт не выводит время считывания

**Источники:** [LENS_SPI_SHADING_DISTORTION_ROLLING_SHUTTER_SPEC.md:140](<agent-tasks/LENS_SPI_SHADING_DISTORTION_ROLLING_SHUTTER_SPEC.md:140>)–`:158`; [SENSOR_PIPELINE_DCG_WIFI_AUTOSTART_SPEC.md:213](<agent-tasks/SENSOR_PIPELINE_DCG_WIFI_AUTOSTART_SPEC.md:213>).

Первый отчёт знает burst5fps (200ms), но внезапно делит **66.7ms** на4000 строк, получая64.8ms readout. Происхождение66.7ms не показано. Другой отчёт приписывает тому же фото-режиму33ms. Геометрия и burst frame interval не определяют line clock, blanking, integration/readout overlap. Ни трассы register timings, ни LED/oscilloscope измерения нет.

**Вердикт:** 33/64.8/65 ms и строгий предел flash-sync1/15s — недоказаны. Даже при известном rolling readout общий интервал одновременной экспозиции зависит от shutter exposure time: короткая вспышка может осветить весь кадр при достаточно длинной общей экспозиции. Формула «вспышка короче readout всегда даёт полосу» неверна как универсальное правило. Статически гарантировать, что механический затвор устраняет любой flicker, также нельзя.

## 15. Silent-патч: проверен возврат из функции, не отключение силового драйвера

**Источник:** [SENSOR_PIPELINE_DCG_WIFI_AUTOSTART_SPEC.md:149](<agent-tasks/SENSOR_PIPELINE_DCG_WIFI_AUTOSTART_SPEC.md:149>)–`:168`, сопутствующие lens/shutter отчёты.

Опкод замены `0x371A88: 04 e0 2d e5 -> 1e ff 2f e1` действительно превращает вход функции в BX LR. Но вызываемая оригиналом0x38D958 в проверенном диапазоне **читает флаги контекста +0x1B4/+0x1BA/+0x1BB и возвращает состояние** через0xE2E8. Нет показанной записи в coil/H-bridge MMIO, нет доказательства, что аргументы0,5,2 означают «первая/вторая шторка», нет полного перечня всех реальных путей actuation.

**Вердикт:** бинарная мутация подтверждена; 0dB,100% электронный спуск, отсутствие механического износа и отсутствие увеличения счётчика не подтверждены. Это не готовый переключатель silent mode. Неуспех такого патча не обесценивает возможность штатного электронного режима, но она должна быть показана корректной state/driver трассой.

## 16. Температура и батарея: реальные ADC-операции не доказывают градусы

**Источники:** `APEX_EXPOSURE_THERMAL_BURST_PAYLOADS_SPEC.md` §2; [DEEP_SYSTEM_ARCH_DIRECTIONS_01_05.md:153](<agent-tasks/DEEP_SYSTEM_ARCH_DIRECTIONS_01_05.md:153>) (раздел4); `RAW_DNG_I2S_AUDIO_BATTERY_ADC_SPEC.md` §4.

В APEX-report ADC driver приписан0x3FE6FC, хотя там BL к0x3FE818/0x3FE7F8 и numeric helpers. Процедура **0x4006FC**, указанная RAW-report, действительно читает packed paired channels, выбирает половину слова и возвращает **16-bit** значение (`lsl #16; lsr #16`), не explicit10-bit mask. Реальный ADC может иметь10бит, но функция этого не доказывает.

«Термальный автомат0xDC618..DC780» не соответствует приведённой расшифровке. На0xDC6A0 находится `3b 00 c1 e5: strb r0,[r1,#0x3B]`, а не событие0x314; на0xDC6EC — `bl0xDCCC0`, не показанный500ms delay. В отчётах одновременно фигурируют45/65°C и65/75/78°C без NTC calibration/R-vs-T таблицы, делителя, опорного напряжения и связки с физическим сенсором.

**Вердикт:** наличие аналогового многоканального чтения подтверждено; температурные пороги, период500ms, 7.4V/3.3V scaling и процентовка battery levels требуют отдельной трассы и измерений. Адрес0x19C18, заявленный DEEP_SYSTEM как battery level checker, содержит `ldrb r0,[sp,#2]; cmp r0,#1; mov pc,lr`, а не перечисленную voltage policy.

## 17. HDMI и RAM-бюджет: нельзя превращать локальные адреса в гарантии

В [MAKERNOTE_EXIF_SHUTTERCOUNT_HDMI_SPEC.md:112](<agent-tasks/MAKERNOTE_EXIF_SHUTTERCOUNT_HDMI_SPEC.md:112>)–`:118` найден реальный HDMI-related state handler и реальные строки `HDMI NO CONNECT`, `TV SUPPORT MODE %X`. Это положительная локализация. Но из неё не доказаны DDC slave0x50/контроллер30130000, preferred-mode negotiation, либо снятие86 overlay paths. `0x348E0` действительно вызывает0xF880, но семантику mailbox/event/renderer нужно трассировать. Патч Clean HDMI проверяется отдельно командой основного аудита, здесь он не считается рабочим.

`APEX...` §3 объявляет5 RAW кадров абсолютным физическим пределом из приблизительных чисел16+6+12+36+10 MiB. Во-первых, эти pools не подтверждены allocator/runtime memory map; во-вторых, перепутаны secinfo names; в-третьих, память alias не равна physical chip size; в-четвёртых, capture может писать кадры на SD параллельно и не хранить всю серию целиком. Десять **одновременно resident uncompressed** кадров требуют >304MB — верная арифметика при такой геометрии, но это не запрет серии из10 кадров. Представлять данный RAM-budget как статически доказанный потолок нельзя.

## Что считать действительным продвижением

1. Проверяемые точки входа, инструкции, строки и ряд data layouts найдены. Особенно полезны некомпрессированные PTBL/secinfo, реальный getter0x3C2EB4, цикл23 записей distortion и словарь ISP diagnostic blocks.
2. Реальные DNG/MP4 позволяют точно восстановить **выходные форматы** и проверить суммарные байты, tags, codec profile. Это хорошая основа открытых парсеров/клиентов.
3. Уже выявлены данные, которые требуют повторной распаковки и повторного semantic audit. Нахождение ошибки декодера само по себе важнее десятков спецификаций, построенных на неверных байтах.
4. До независимой открытой прошивки остаются не продемонстрированные здесь boot handoff, реальный аппаратный memory/peripheral map, init clocks/DRAM/interrupts, drivers sensor/display/lens/storage, scheduler и capture pipeline. Таблица адресов закрытых функций помогает модификации vendor-firmware, но не является её открытой реализацией.

## Граница завершения

Центральные выводы новых исследовательских документов просмотрены и сопоставлены; глубокая проверка выполнена для 17 групп утверждений выше. Wi-Fi/BLE, упаковка/boot/update, практические патчи и payload ABI анализируются другими участниками данного аудита. Не проверены осциллографом реальные линии MFT/I2C/HDMI, не измерены clocks/температура/readout/noise, не выполнялся ни один новый патч на камере. Объявлять такие исходы подтверждёнными до соответствующего evidence нельзя.

## Матрица покрытия всех новых документов верхнего уровня

Это перечень новых исследовательских документов `agent-tasks/` от 16 октября и статуса **моей** проверки, а не заявление об исчерпывающем реверсе. Патчи, упаковку и сетевую часть параллельно проверяют остальные части аудита. Ссылки § относятся к данному отчёту.

| Документ | Центральное утверждение | Что проверено и статус |
|---|---|---|
| `ADVANCED_FRONTIERS_CDAF_LENS_APEX_ESHUTTER.md` | CDAF, peaking, mFTS, electronic shutter полностью раскрыты | **Частично:** найден getter, но перепутаны имена, не доказаны ready semantics, framebuffer/zero latency/silent; §12–15. |
| `ADVANCED_FRONTIERS_WIFI_LOG_GYRO_BULB.md` | STA, 12 EV Log, Gyroflow, Bulb 71 min | **Просмотрено, не полная проверка:** численные свойства Log/noise/readout не следуют из адресов; физический mapping спорен§8–10. Wi-Fi/Gyro/Bulb требует отдельной трассы. |
| `ADVANCED_RESEARCH_TRACKS_01_05.md` | UVC, SD bootstrap, MFT, 24-bit LPCM, BLE | **Частично:** LPCM-структура опровергнута§4, MFT getter установлен§12; исполнение черезESTEG не найдено§10. UVC/BLE отданы отдельному аудиту. |
| `APEX_EXPOSURE_THERMAL_BURST_PAYLOADS_SPEC.md` | APEX, thermal ADC, потолок 5 RAW, 3 resident payloads | **Частично:** неверный адрес ADC/thermal instructions§16, ошибочный RAM-budget§11/17; payloads отдельный аудит. Сам aperture-ratio algorithm не переаудирован целиком. |
| `CORE2_SUBCPU_AND_LIVEVIEW_NETWORK_SPEC.md` | dual ARM926, Core 2 H264, flash 0x7600/8 MB, UDP | **Частично:** PTBL identity/sector ошибочны§11, топология не доказана§8; UDP клиенты/pcap отдельный аудит. |
| `DEEP_RESEARCH_TRACKS_01_04.md` | bitrate, OSD, Log, IPL | **Частично:** MPU/CPU и границы hardware claims§8–11; framebuffer формат/latched gamma не установлены этой проверкой. Bitrate/boot отдельно. |
| `DEEP_REVERSE_ENGINEERING_LENS_SHUTTER_STREAM.md` | iris, 0 dB electronic shutter, Core 2 clock | **Частично:** silent-function interpretation опровергнута§15, topology§11; iris direction/clock units нуждаются в consumer trace. |
| `DEEP_REVERSE_ENGINEERING_UVC_HDMI_LENS_WIFI.md` | UVC, 100% Clean HDMI, RX lens MCU, STA | **Частично:** claims hardware гарантии не принимаются§17, ARM926/MPU противоречие§8. RX lens blob не проверялся здесь. UVC/HDMI патчи/STA отдельно. |
| `DEEP_SYSTEM_ARCH_DIRECTIONS_01_05.md` | lens microsteps,LCD,I2S,thermal,NVRAM | **Проверено выборочно:** microstep setter и battery checker неверно поняты§12/16; I2S base подтверждён§4; температурная калибровка/LCD-format не доказаны. |
| `FIRMWARE_INTEGRITY_FLASHING_AND_FOCUS_STACKING.md` | zero crypto, universal SD flashing, stacking API | **Частично:** mFTS getter corroborated§12; широкий вывод zero crypto/updater acceptance здесь не проверен и передан boot-аудиту. |
| `FULL_FIRMWARE_MAP.md` | полная карта, ARM926+MPU, 54 секции, MMIO | **Частично:** оригинальный SHA подтверждён, secinfo/PTBL положительные§11; ARM926/MPU несовместимость§8. Имя каждой периферии и все54секции не переаудированы. |
| `HARDWARE_FLASHING_ESTEG_LOG_OVERCLOCK_SPEC.md` | готовность к прошивке, 3 инструкции ESTEG, 100 Mbps, Log, Gyro | **Частично:** отсутствие штатного переходаESTEG подтверждено§10; докладываемое имяFastSRAM/execute guarantee не доказано. Hook/pack/bitrate/Gyro отдельно. |
| `IMAGE_AND_VIDEO_STORAGE_FORMAT_SPEC.md` | полная спецификация RAW/MP4 | **Опровергнуто в важных полях:** RAWgeometry/blacklevel/stripcount§3,универсальныйHighProfile§5;несжатый12bitRGGB иAAC48k stereo подтверждены§3–4. |
| `ISP_COLOR_BITRATE_ESTEG_SPEC.md` | gamma LUT, bitrate Core 2, ESTEG | **Частично:** словарьISP literal blocks подтверждён§13; mapping core2/SD loader не считается доказанным§10–11; реальный100Mbps/Log output не измерен. |
| `LENS_FOCUS_AUDIO_CALIBRATION_STA_SPEC.md` | focus getter, steps, AUDIOADJ, STA | **Проверено выборочно:** getter address/endian неверны§12; gain calibration не равна физическомуADC/noise proof§4/16;STA отдельно. |
| `LENS_SPI_SHADING_DISTORTION_ROLLING_SHUTTER_SPEC.md` | точная распиновка 11 контактов, 23 spline nodes, shading, 64.8 ms | **Проверено выборочно:**23-write loop подтверждён;STR не saturation;pinout/физические числа/rolling timing не доказаны§13–14. |
| `MAKERNOTE_EXIF_SHUTTERCOUNT_HDMI_SPEC.md` | ASDK fields, shutter counter, HDMI | **Ключевые выводы опровергнуты:** compare вместоcountercopy;реальныйYIMakerNote,ложный32bytecopy§6–7;HDMI state strings подтверждены ограниченно§17. |
| `RAW_DNG_I2S_AUDIO_BATTERY_ADC_SPEC.md` | DNG template, I2S/AAC→LPCM, intervalometer, ADC | **Частично/ошибочно:**RAWBackwardVersion/internalstride§3;video geometry выдана заaudio§4;ADC reader подтверждён с16bitreturn§16;intervalometer не исполнялся. |
| `REPACKED_FIRMWARE_AND_HEADLESS_PAIRING_SPEC.md` | контейнер готов к SD, autopair | **Просмотрено; полноценная проверка отдельно:** аппаратная работоспособность не следует из внутреннегоrepack roundtrip; см. отдельныеboot/patch результаты. |
| `SENSOR_PIPELINE_DCG_WIFI_AUTOSTART_SPEC.md` | sensor states, DCG ISO 400, slave 0x34, SoftAP, silent | **Ключевые выводы опровергнуты/отозвать:**DCG/I2C из спорных decodedbytes§1–2; silent не доказан§15;state-branchcode реальный, физическиеmode mappings не установлены. |
| `SOFTWARE_DEEP_DIVE_DUALCORE_AND_ESTEG.md` | dual ARM926, ESTEG grammar, RAM exec, IPC | **Частично:**ESTEG-wrapperреальный;nativeexecution guarantee неверна§10;dual identicalcores не доказаны§8/11;HTTPevent semantics отдельно. |
| `SUPERRES_WIFICMD_GATT_PANIC_SPEC.md` | 50 MP pipeline, shell, GATT, MPU/crash | **Частично:**MPUprogramming подтверждено,размеры неправильноdecoded§8–9;50MP/shell/GATT/доставкуpanicdump здесь не переаудировали. |
| `OPEN_SOURCE_PROGRESS_LOG.md` | суммарные прорывы и полный реверс | **Проверено как вторичный источник:** поздние записи повторяют опровергнутыеDCG,I2C,counter,silent выводы§1–2, §6, §15. Журнал нельзя использовать как независимое подтверждение. |
| `METHODOLOGY.md` | требования иерархии доказательств | **Просмотрено как политика, не технический факт:** labels `[статически]` не заменяют сохранённые первичные байты, faithful decoding,consumertrace иruntime. |

Отдельная запись [OPEN_SOURCE_PROGRESS_LOG.md:124](<agent-tasks/OPEN_SOURCE_PROGRESS_LOG.md:124>) ссылается на `INDEPENDENT_FIRMWARE_AUDIT_AND_FACTCHECK.md`. В проверенном верхнем каталоге `agent-tasks/` такого файла нет. Возможное нахождение в другом каталоге надо отдельно подтвердить; ссылка в журнале сама по себе не даёт проверяемого доказательства «полного независимого аудита».
