# REA RC API, проход 1: таблица `0x6b86ac`, диспетчер, словари значений и цепочка отказа 404

Дата: 2026-10-24, Europe/Belgrade. Роль: второй независимый исследователь (`task-5`).
Входы — только чтение: `derived/trusted/{text,rodata,data}.decompressed`; SHA-256 сверены с [`derived/trusted/MANIFEST.json`](../derived/trusted/MANIFEST.json) программно перед каждым запуском:
`.text` = `d4473ea2…df65`, `.rodata` = `128e19ea…e7fea`, `.data` = `0938ef22…1a4`.
Метод и границы среды — [REA_TOOLCHAIN_AND_METHOD_RU.md](REA_TOOLCHAIN_AND_METHOD_RU.md). Камера недоступна: всё `[Статически]`; runtime-поведение — `[ГИПОТЕЗА]` / `[Проверено на камере: нет]`.
Декодеры: Capstone 5.0.7 (линейный A32-sweep с пропуском невалидных слов) + GNU `arm-none-eabi-objdump -D` 2.46.1 по ELF-обёрткам `/tmp/m1elf/*.elf` как второй декодер.
Evidence: [`evidence/rea-rcapi-first-pass.json`](../evidence/rea-rcapi-first-pass.json), генератор [`evidence/rea-rcapi-first-pass.py`](../evidence/rea-rcapi-first-pass.py) (только читает и проверяет SHA; exit 0).

---

## 1. (a) Таблица 45 пар `{name, handler}` по `0x6b86ac` — восстановлена побайтово

`[Статически]` `.rodata` `0x6b86ac` — массив из 45 записей по 8 байт `{uint32 name_ptr; uint32 handler}`; следующие 8 байт (`0x6b86ac+360 = 0x6b8814`) — уже строка `RC only one`, т.е. терминатора-записи нет, таблица кончается по счётчику 45 (точное число подтверждено копированием в роутере: `mov r2,#0x168` = 360 байт, `0x15689c`).

Проверка формы: при `i=45` первое слово (`0x6f204352`) не является указателем в `.rodata` — граница таблицы подтверждена отрицательным контролем.

| # | name | name_ptr | handler |
|---:|---|---|---|
| 0 | `GetFileList` | `0x6b8492` | `0x154d2c` |
| 1 | `GetFileInfo` | `0x6b849e` | `0x154fc8` |
| 2 | `GetFile` | `0x6b842a` | `0x1550e8` |
| 3 | `DeleteFile` | `0x6b856a` | `0x155290` |
| 4 | `DeleteMLFile` | `0x6b8575` | `0x155380` |
| 5 | `CheckPreUpdate` | `0x6b8582` | `0x1554a0` |
| 6 | `UpdateFW` | `0x6b8591` | `0x1554bc` |
| 7 | `UpdateLenFW` | `0x6b84aa` | `0x1554dc` |
| 8 | `GetCameraStatus` | `0x6b8452` | `0x1554f8` |
| 9 | `GetMLFileList` | `0x6b84ca` | `0x15550c` |
| 10 | `UploadML` | `0x6b859a` | `0x155544` |
| 11 | `CloseAP` | `0x6b8432` | `0x1555f0` |
| 12 | `RCStartRemoteCtl` | `0x6b85a3` | `0x155600` |
| 13 | `RCStopRemoteCtl` | `0x6b8462` | `0x155614` |
| 14 | `RCMeteringModeSet` | `0x6b84d8` | `0x155620` |
| 15 | `RCFocusModeSet` | `0x6b85b4` | `0x155688` |
| 16 | `RCImageQualitySet` | `0x6b84ea` | `0x1556ec` |
| 17 | `RCImageAspect` | `0x6b84fc` | `0x155754` |
| 18 | `RCFileFormatSet` | `0x6b8472` | `0x1557bc` |
| 19 | `RCDriveModeSet` | `0x6b85c3` | `0x155828` |
| 20 | `RCFNSet` | `0x6b843a` | `0x15588c` |
| 21 | `RCShutterSpeedSet` | `0x6b850a` | `0x155938` |
| 22 | `RCEVSet` | `0x6b8442` | `0x1559a0` |
| 23 | `RCISOSet` | `0x6b85d2` | `0x155a08` |
| 24 | `RCWBSet` | `0x6b844a` | `0x155a70` |
| 25 | `RCChooseColorMode` | `0x6b851c` | `0x155b8c` |
| 26 | `RCSwitchDialMode` | `0x6b85db` | `0x155bf0` |
| 27 | `RCDoFocus` | `0x6b852e` | `0x155c5c` |
| 28 | `RCDoShooting` | `0x6b85ec` | `0x155e0c` |
| 29 | `RCCancelShooting` | `0x6b85f9` | `0x155e1c` |
| 30 | `RCCancelShooting1` | `0x6b8538` | `0x155f28` |
| 31 | `StartMovieStream` | `0x6b860a` | `0x155f88` |
| 32 | `StopMovieStream` | `0x6b8482` | `0x156118` |
| 33 | `PauseMovieStream` | `0x6b861b` | `0x156140` |
| 34 | `ResumeMovieStream` | `0x6b854a` | `0x156160` |
| 35 | `ChangeCurrentFrame` | `0x6b862c` | `0x156180` |
| 36 | `RCMFAdjust` | `0x6b863f` | `0x1562a0` |
| 37 | `RCDShootCntSet` | `0x6b864a` | `0x156378` |
| 38 | `VideoRecordingStart` | `0x6b84b6` | `0x15640c` |
| 39 | `VideoRecordingStop` | `0x6b8659` | `0x156414` |
| 40 | `RCVideoFormatSet` | `0x6b866c` | `0x15641c` |
| 41 | `RCVASwitchSet` | `0x6b855c` | `0x156484` |
| 42 | `RCVAVolSet` | `0x6b867d` | `0x156588` |
| 43 | `RCVANoiseReduceSet` | `0x6b8688` | `0x156614` |
| 44 | `RCEisSwitchSet` | `0x6b869b` | `0x1566b0` |

Положительные контроли (заданы владельцем/прошлыми проходами) сошлись **точно**:
* `RCVideoFormatSet` → `0x15641c` (совпадает с [`VIDEO_FORMAT_ENUM_CONSUMER_RU.md`](VIDEO_FORMAT_ENUM_CONSUMER_RU.md) и `rcvideoformatset-solved.md`);
* `RCISOSet` → `0x155a08` — это **handler из таблицы имён**; `0x1629c0` из задания — это **case диспетчера** (`type=0x1d`), оба адреса верны, это разные уровни (см. §2);
* `RCStartRemoteCtl` → `0x155600`, `RCStopRemoteCtl` → `0x155614`, `RCVASwitchSet` → `0x156484`, `RCEisSwitchSet` → `0x1566b0` — совпадают с `agent-tasks/AGENT_RESULT_04_all_parameter_keys.md`.

## 2. Диспетчеризация: две таблицы, `type` — выход обработчика

`[Статически]` После успешного обработчика роутер `0x15674c` берёт слово `[0xc1514bb0]` (type) и:
* `type ≤ 0x12` — `blx` по копии таблицы `0x6b8304` (19 слов, копируется `mov r2,#0x4c`, литерал `0x156984`): `0x1547e0,0x1547e8,0x154804,0x154860,0x154908,0x1549b8,0x1549e4,0x154a00,0x154b10,0x154b40,0x154b48,0x154b64,0x154b78,0x154b9c,0x154bac,0x154bb4,0x154bbc,0x154bc4,0x154bc8`;
* `type > 0x12` — `0x1623f8(type−0x13, value, fp)`; внутри `0x322414` → `r4 = type−0x13`, `0x18dbb0` копирует 23 слова из `0x833044` (литерал `0x162788`) и `0x162420: ldr r3,[sp,r4,lsl#2]; 0x162428: blx r3`.

`[Статически]` Таблица `0x833044` (23 слова): `0x162750, 0x162880, 0x162890, 0x162900, 0x162908, 0x162910, 0x16296c, 0x162994, 0x1629b0, 0x1629b8, 0x1629c0, 0x1629c8, 0x162a10, 0x162a4c, 0x162adc, 0x162b18, 0x162b40, 0x162b9c, 0x162ba4, 0x162bac, 0x162bb4, 0x162bc0, 0x162bc8`.

`[Статически]` Выходной объект — `.data`/BSS-слово `0xc1514bb0`: handler пишет `{type, value_ptr}` через общий хелпер `0x1569c0` (`str r0,[r1]; cmp r0,#0; movge r0,r2; stmge r7,{r0,r1}`) либо прямым `stm`; роутер передаёт обработчику указатель на него в `[sp]` (`0x156818: str r5,[sp]`, `r5 = 0xc1514bb0`), а сам обработчик читает его через `0x384d90: ldr r7,[sp,#0x18]` после своего `push {r4,r5,r6,r7,sl,lr}`.

## 3. (b) Команды настроек: handler → type → case → RAM → применение

`[Статически]` Все «сеттеры», прошедшие диспетчер, кроме `RCSwitchDialMode`/`RCDoFocus`/`RCDoShooting`/`RCMFAdjust`, в конечном счёте вызывают `0x15dd0c(channel, value)`; `0x15dd0c` пишет `channel` в `[0xc1515200+0x18]` и хвостом уходит в `0x15c5bc(channel, −1)` — фактический применятель параметра (`0x15dd0c` = `ldr r0,[0x15d350]; str r4,[r0,#0x18]; mov r0,r4; pop; b 0x15c5bc`). Само применение `0x15c5bc` в этом проходе не разобрано — это граница (см. §8).

| Команда | handler | type | case | ключ параметра | словарь значений | RAM-ячейка (куда пишется индекс/значение) | канал `0x15dd0c` |
|---|---|---:|---|---|---|---|---:|
| `RCMeteringModeSet` | `0x155620` | `0x14` | `0x162880` | `MeteringMode` (12) | id 0 | `0xc1514b14` | `0x10` |
| `RCFocusModeSet` | `0x155688` | `0x15` | `0x162890` | `FocusMode` (9) | id 1 | `0xc1514b18` | спец. ветка `0x15e9bc/0x162f74/0x15dd0c(0xb,1)` |
| `RCImageQualitySet` | `0x1556ec` | `0x16` | `0x162900` | `ImageQuality` (12) | id 2 | `0xc1514b1c` | `2` |
| `RCImageAspect` | `0x155754` | `0x17` | `0x162908` | `ImageAspect` (11) | id 3 | `0xc1514b20` | `3` |
| `RCFileFormatSet` | `0x1557bc` | `0x18` | `0x162910` | `FileFormat` (10) | id 4 (`0xdd0d4: mov r2,#4`) | `0xc1514b24` | `8` + ветки для `3/4/5/6` |
| `RCDriveModeSet` | `0x155828` | `0x19` | `0x16296c` | `DriveMode` (9) | id 5 | `0xc1514b28` | `0x27`/`0x64` по значению |
| `RCFNSet` | `0x15588c` | `0x1a` | `0x162994` | `Fnumber` (7) | — (число, не словарь) | `0xc1514b2c` | `0x14` |
| `RCShutterSpeedSet` | `0x155938` | `0x1b` | `0x1629b0` | `ShutterSpeed` (12) | id 7 | `0xc1514b30` | `0x13` |
| `RCEVSet` | `0x1559a0` | `0x1c` | `0x1629b8` | `EV` (2) | id 8 | `0xc1514b34` | `0x12` |
| `RCISOSet` | `0x155a08` | `0x1d` | `0x1629c0` | `ISO` (3) | id 9 | `0xc1514b38` | `5` |
| `RCWBSet` | `0x155a70` | `0x1e` | `0x1629c8` | `WB` (2, строка в `.text` `0x152808`) | id 13 | `0xc1514b3c` | `0x18` |
| `RCChooseColorMode` | `0x155b8c` | `0x1f` | `0x162a10` | `ColorMode` (9) | id 11 | `0xc1514b40` | `0x69` |
| `RCSwitchDialMode` | `0x155bf0` | `0x20` | `0x162a4c` | `DialMode` (8) | id 12 (`0x739a4`) | `0xc1514b44` | GUI-сообщение `0x63` c кодом 13, не `0x15dd0c` |
| `RCDoFocus` | `0x155c5c` | `0x21` | `0x162adc` | `Mode`/`Posx`/`Posy` | — | `0xc1514b48` | `0x1630ac` |
| `RCDoShooting` | `0x155e0c` | `0x22` | `0x162b18` | — | — | `0xc1514b4c` | `0x163398` |
| `RCMFAdjust` | `0x1562a0` | `0x23` | `0x162b40` | `Operation` (9, `.text` `0x1564e4`) | значения `NearF/NearS/FarF/FarS` | `0xc1514b90` (+4 = значение) | GUI-сообщение `0x10` |
| `RCDShootCntSet` | `0x156378` | `0x24` | `0x162b9c` | `Cnt` (3) | — | `0xc1514b98` | `0x28` |
| `RCVideoFormatSet` | `0x15641c` | `0x25` | `0x162ba4` | `Resolution` (10) | id 14 | `0xc1514b9c` | `0x66` |
| `RCVASwitchSet` | `0x156484` | `0x26` | `0x162bac` | `Operate` (7, `.text` `0x156528`), `ON`/`OFF` | — | `0xc1514ba0` | `0x2a` |
| `RCVAVolSet` | `0x156588` | `0x27` | `0x162bb4` | `Vol` (3) | — | `0xc1514ba4` | `0x2b` (value−1) |
| `RCVANoiseReduceSet` | `0x156614` | `0x28` | `0x162bc0` | `Operate`, `ON`/`OFF` | — | `0xc1514ba8` | `0x2c` |
| `RCEisSwitchSet` | `0x1566b0` | `0x29` | `0x162bc8` | `Operate`, `ON`/`OFF` | — | `0xc1514bac` | `7` |
| `RCStartRemoteCtl` | `0x155600` | `0x13` | `0x162750` | — | — | `0xc1514b10` | ветка «старт» ставит байт `c143450c=1` |
| `RCStopRemoteCtl` | `0x155614` | `0x13` | `0x162750` | — | — | `0xc09c1cfc` | общая ветка `0x162750` |

**Что именно пишет handler.** Схема одна (пример `RCISOSet`, `0x155a08–0x155a6c`): `push`+`0x384d90` (получить `JSON base`, `params base`, `out`) → цикл `0x15699c`/`0x156aec` по параметрам → сравнение длины ключа (`0x155a20: cmpeq r2,#3`) → `0x1900c0` (memcmp с `0x6b83c8 "ISO"`) → при совпадении `0x156a68` + `mov r2,#9` + `bl 0x154c44` (поиск значения в словаре id 9) → `ldr r1,[0x155aec]=0xc1514b38`; `mov r2,#0x1d`; `bl 0x1569c0` → `str r0,[c1514b38]` (индекс значения) и `{0x1d, 0xc1514b38}` в выходной объект.

`[Статически]` Подтверждение приёма значения (как требовалось в задании): **да, на уровне парсера**. Для `RCVideoFormatSet` — ровно как в [`VIDEO_FORMAT_ENUM_CONSUMER_RU.md`](VIDEO_FORMAT_ENUM_CONSUMER_RU.md): `0x15646c mov r2,#14` → `0x154c44` ищет строку в словаре `id=14` (база `0xc09c1d00`, stride `0x148`), `0x156474 ldr r1,[0x156524]=0xc1514b9c`, `0x156478 mov r2,#0x25`, `0x15647c bl 0x1569c0` → запись индекса в `c1514b9c` и пара `{0x25,&c1514b9c}`; при невалидном значении `0x154c44` возвращает отрицательное, `0x1569c0` пишет его в RAM и **не** создаёт выходную пару, после чего handler уходит в `0x1131cc` = `mvn r0,#0; pop` → `-1`.
`[Статически]` Для `RCISOSet` то же с `id=9`, `c1514b38`, `{0x1d,&c1514b38}`; case `0x1629c0 = mov ip,#5; b 0x162884` → `0x15dd0c(5, индекс)`.

## 4. Словари значений (`0xc09c1d00`, 15 записей, stride `0x148`)

`[Статически]` Формат записи: `+0 = id`, `+4 = count`, далее `count` указателей на строки. Прочитаны все 15 записей; это и есть точный перечень принимаемых значений (в отличие от «примерных» списков в старых отчётах):

| id | назначение (по команде) | значения |
|---:|---|---|
| 0 | `RCMeteringModeSet` | `Spot`, `Multi`, `CenterWeighted` |
| 1 | `RCFocusModeSet` | `S-AF`, `C-AF`, `MF`, `MF-PEAK` |
| 2 | `RCImageQualitySet` | `50`, `27`, `20`, `16`, `14`, `8`, `3`, `VGA` |
| 3 | `RCImageAspect` | `4:3`, `16:9`, `3:2`, `1:1` |
| 4 | `RCFileFormatSet` | `JPG-S`, `JPG-M`, `JPG-L`, `RAW`, `RAWJ-S`, `RAWJ-M`, `RAWJ-L` |
| 5 | `RCDriveModeSet` | `Single`, `Continuous`, `2SDelay`, `10SDelay` |
| 6 | `RCFNSet` | `1.8`…`11.0` (21 значение) — **handler использует не словарь** (см. §3), запись всё же есть |
| 7 | `RCShutterSpeedSet` | 78 значений: `60s`…`1s`, `1/1.3s`…`1/8000s`, `BULB`, `TIME2`, `TIME5`, `TIME10`, `TIME20`, `TIME` |
| 8 | `RCEVSet` | 31 значение: `0.0`, `5.0`…`-5.0` шагом 0.3–0.5 (`5.0,4.7,4.3,4.0,3.7,3.3,3.0,2.7,2.3,2.0,1.7,1.3,1.0,0.7,0.3,-0.3,…,-5.0`) |
| 9 | `RCISOSet` | `Auto`, `100`, `200`, `400`, `800`, `1600`, `3200`, `6400`, `12800`, `25600` |
| 10 | (не привязан к сеттеру в этом проходе) | 55 значений `2000`…`11500` (похоже на цветовую температуру CWB; `[ГИПОТЕЗА]`) |
| 11 | `RCChooseColorMode` | `Standard`, `Vivid`, `Portrait`, `NaturalBW`, `HContrastBW`, 6-я запись — **нулевой указатель** |
| 12 | `RCSwitchDialMode` | `Auto`, `P`, `A`, `S`, `M`, `Scene` |
| 13 | `RCWBSet` | `Auto`, `Sunny`, `Shadow`, `Cloudy`, `Incandescent`, `CWB` + числовые `2000`…`11500`? (в этой записи 6 строк, числовые — отдельная ветка) |
| 14 | `RCVideoFormatSet` | `4K_30`, `4K_24`, `1920_24`, `2880_24`, `2K_30`, `FHD_60`, `FHD_30`, `FHD_24`, `720P_60`, `720P_30`, `720P_24`, `VGA_240`, `4K_30_LOW` |

Замечание `[Статически]`: у записи 11 (`ColorMode`) 6-й указатель = `0x0` — если `count=6`, шестое значение без строки; обработчик `RCChooseColorMode` сравнивает через `0x154c44`, так что фактически принимаются 5 первых строк. Это совпадает с приложением (5 стилей), но требует runtime-проверки.

## 5. (c) Транспорт, формат и цепочка 404

### 5.1. Путь запроса `[Статически]`

`0x14f594` (case обработчика входящего сетевого события `0x14e3ac`):
```
0x14f594: ldr r4,[r4,#4]        ; контекст запроса
0x14f598: bl 0x163a64           ; проверка состояния (0xe8770(0xc1434550)); cmp r0,#2
0x14f5ac: bl 0x14f3f8           ; URL-decode: %XX -> байт, '+' -> пробел (0x14f400–0x14f478)
0x14f5b0: ldr r5,[r4,#8]        ; буфер URL
0x14f5b4: add r0,r5,#7          ; JSON начинается с 8-го байта URL ⇒ префикс ровно 7 символов
0x14f5b8: bl 0x190130           ; strlen
0x14f5c4: add r0,r5,#7
0x14f5c8: bl 0x15674c           ; JSON-роутер (r0=json, r1=len, r2=[r4+4])
0x14f5cc: cmn r0,#1             ; == -1 ⇒ 404-ветка
0x14f5d4: bl 0x154c34           ; выставить флаг HTTP-404
0x14f5e8: bl 0x1510a0           ; отправить ответ: code=1000 ("http general")
```
Префикс в 7 символов — это `/?data=` (`/`,`?`,`d`,`a`,`t`,`a`,`=`); совпадает с реальным URL всех трёх приложений владельца: `GET http://192.168.0.10/?data=<json>` ([`yi-m1-remote-control/app/camera_session.py`](../../yi-m1-remote-control/app/camera_session.py), [`yi-m1-ios/YiM1Core/Sources/YiM1Core/HTTPClient.swift`](../../yi-m1-ios/YiM1Core/Sources/YiM1Core/HTTPClient.swift)).

`[Статически]` `0x14f3f8` — самописный URL-декодер (`cmp r1,#0x25` (`%`), hex-цифры `subge #0x37`, `andge #0xdf`; `cmp r1,#0x2b` (`+`) → пробел), т.е. прошивка ожидает URL-encoded JSON в query, а не тело POST.

### 5.2. JSON-парсер и поиск команды `[Статически]`

`0x15674c` (единственный caller — `0x14f5c8`):
```
0x15674c push {r4..fp,lr}; sub sp,#0x1a8
0x156758 ldr r5,[0x1567dc]=0xc1514bb0      ; выходной объект {type,ptr}
0x15675c mov r7,r0                          ; JSON base
0x156760 add r4,r5,#0x10                    ; буфер разобранных параметров (0xc1514bc0)
0x15677c bl 0x160438 ; 0x156794 bl 0x1601f4 ; парсер: init и число параметров r8
0x1567e0..0x156804: цикл по параметрам, ищет ключ длины 7 и memcmp с "command" (строка 0x156978 = "command\0")
0x15689c mov r2,#0x168        ; 360 = 45*8
0x1568a0 ldr r1,[0x1567d0]=0x6b86ac   ; копия таблицы 45 пар в стек
0x1568b0..0x15690c: цикл по 45 именам, сравнение длины и memcmp имени с значением "command"
0x1568fc ldreq ip,[r0,#0x38] ; handler = table[i+1] (+4 от пары на стеке)
0x156914 cmp ip,#0; bne 0x156818
0x156818 str r5,[sp]          ; обработчик читает out-объект как [sp+0x18] после push
0x15681c bl 0x326890          ; r3=params(r4), r2=json(r7)
0x156820 bl 0x2f57e0          ; r1=fp, r0=param_count(r8)
0x156824 bl 0x32010c          ; = mov r8,lr; blx ip; cmp r0,#0; mov pc,r8  ← вызов handler
0x156828 bne 0x156970         ; handler вернул != 0 ⇒ выход без диспетчеризации
0x15682c ldr r4,[r5]          ; type
0x156830 bl 0x1626ac          ; = 0x14e530(0xc14344fc): ldrsb r0,[..,#0x10] = [0xc143450c]
0x156834 cmp r0,#0 / cmpne r4,#0x13
0x15683c beq 0x156924         ; state==0 ИЛИ type==0x13 ⇒ сразу диспетчер
0x156840 ldr r0,[0x1567d4]=0xc15535c8 ; проверка «шины» команд
0x156844 bl 0x14f2e4          ; ldrsb r1,[r0]; cmp r1,#0
0x156848 bl 0xc3040           ; если 0: strbeq 1,[r0] — «захватить»
0x15684c beq 0x156924         ; захватили ⇒ диспетчер
0x156850 ldr r2,[r0,#4]; add r2,#1; str r2,[r0,#4]  ; счётчик конфликтов
0x156864 ldr r0,[0x1567d8]=0x5eb                     ; 1515
0x15686c memcpy(11) из 0x6b8814 = "RC only one"
0x156884 bl 0x156a58          ; ответ {"code":1515,"data":"rc only one"}
```
* **Авторизации/токена/сессии в этом пути нет.** Ни проверки cookie, ни пароля, ни идентификатора клиента в `0x15674c`, `0x14f594`, `0x15692c/0x1623f8` нет. Единственные «ворота» — состояние `0xc143450c` и захват `0xc15535c8` (см. ниже). Это согласуется с тем, что все три приложения шлют запросы без аутентификации.
* **Очередь/одна команда за раз** реализована именно `c15535c8`: `0` — свободно → `0xc3040` ставит `1` (`moveq r1,#1; strbeq r1,[r0]`), команда исполняется; иначе ответ `{"code":1515,"data":"rc only one"}`. Это машинное подтверждение наблюдения приложений («camera cannot handle concurrent HTTP», `{"code":1515,"rc only one"}`).

### 5.3. Почему был 404 и что это на самом деле `[Статически + эмпирика владельца]`

`[Статически]` Механизм ровно один: при `-1` от роутера вызывается `0x154c34`:
```
0x154c34: ldr r1,[pc,#-0x1cc]  ; literals 0x154a70 = 0xc1515200 (контекст HTTP-ответа)
0x154c38: mov r0,#1
0x154c3c: str r0,[r1,#0xf00]   ; флаг «отвечать 404»
0x154c40: bx lr
```
и отправитель `0x150fcc`:
```
0x151028: ldr r0,[r4,#0xf00]; cmp r0,#1
0x151030: moveq r0,#404 (0x194); streq 0,[r4,#0xf00]   ; HTTP 404 и сброс флага
0x15103c: movne r0,#200 (0xc8)                          ; иначе HTTP 200
0x151048: str r0,[sp,#0x18]                              ; статус в запись ответа
```
`-1` роутера получается в двух случаях: (1) в JSON нет ключа `command`/парсер вернул ≤0 (`0x15691c: mvn r0,#0`); (2) handler не нашёл свой параметр или его значение не прошло словарь — тогда handler уходит в `0x1131cc = mvn r0,#0; pop`, роутер видит `r0=−1`. **Оба случая дают один и тот же HTTP 404 с HTML-страницей**, поэтому «несуществующая команда» и «команда без параметра» неотличимы для клиента — это и есть корень многолетнего ложного вывода о «неподключённых» командах. Ровно этот эффект зафиксирован владельцем эмпирически: `RCISOSet+ISO → 200`, `RCISOSet` без параметра → `404`, в одной сессии (`fable research/live-testing-findings.md` §7).

`[Статически]` Т.е. **404 — не отсутствие handler'а**: все 45 имён есть в таблице, и `RCVideoFormatSet` обрабатывается `0x15641c`; 404 приходил из-за неверного имени параметра (`VideoFormat/Value/Mode` вместо `Resolution`) — а после находки ключа команда заработала (см. §6).

## 6. (d) Приложения владельца — что и как шлют (кратко, детали в проходе 2)

`[Статически, по исходникам приложений]` Три клиента, один и тот же транспорт `GET http://192.168.0.10/?data=<urlencoded JSON>`:
1. **`yi-m1-remote-control/app/camera_session.py`** (`_send`, строка ~310): после Wi-Fi `RCStartRemoteCtl`, ошибка разбирается как HTTP 200 + `{"code":…}`; все запросы через один поток/очередь.
2. **`yi-m1-ios/YiM1Core`** (`HTTPClient.swift`, `SettingCatalog.swift`): тот же URL; каталог `SettingCatalog.commandInfo` отдаёт `{command, param}` для всех настроек, включая `RCISOSet→ISO`, `RCVideoFormatSet→Resolution`, `RCEisSwitchSet/RCVASwitchSet/RCVANoiseReduceSet→Operate`, `RCVAVolSet→Vol`. Комментарий в `HTTPClient.swift` фиксирует на живой камере: «camera cannot handle concurrent HTTP» → `{"code":1515,"rc only one"}`, и что камера возвращает 404-HTML на неизвестную команду.
3. **`yi-m1-field-monitor/app/monitor/Settings.h`** (Qt): полный каталог `field/command/param/values` — сгенерирован из iOS-каталога; `CameraControl.cpp` шлёт `{"command":cmd,"<param>":"<value>"}` и делает `RCStartRemoteCtl` перед сессией. Это и есть «приложение владельца» для полевого монитора.

`[Статически, по документации владельца]` 404 у `RCVideoFormatSet` решён **на уровне приложения**: ключ `Resolution` + значение из словаря id 14, затем подтверждение по метаданным live view/записи (`fable research/rcvideoformatset-solved.md`). Это **не** firmware-блокировка: handler `0x15641c` в прошивке есть и принимает значение (см. §3).

## 7. (e) Предварительный ответ: что закрывает Патч B, а что нет

`[Статически]` Патч B (`0x14f9c4: bl 0x1862fc → bl 0x14fe54`, см. [`REA_0X1D00_PATCH_SPEC_RU.md`](REA_0X1D00_PATCH_SPEC_RU.md)) снимает только consent-гейт BLE-пары. После успешной пары и `RCStartRemoteCtl`:
* все команды настроек из §3 **достижимы** через HTTP: handler есть, ключ параметра и словарь значений известны, `404` больше не мешает;
* firmware-предусловий «нужен режим remote control» для сеттеров **нет**: роутер пускает команду и при `c143450c==0` (до `RCStartRemoteCtl`), а после старта сессии требует лишь свободный `c15535c8` (одна команда за раз);
* ограничения уровня железа/режима (`4K_24`, `4K_30_LOW`, `2880_24`, `1920_24` откатываются, `Fnumber` без объектива и т.п.) — это **не** отсутствие handler'а, а поведение применяющего слоя `0x15c5bc`/сенсора; статически граница не закрыта.

## 8. Критика собственного вывода и границы

1. `[Статически]` «Handler есть» ≠ «значение применилось». Между case и реальным эффектом стоит `0x15dd0c → 0x15c5bc(channel, −1)`, который в этом проходе **не разобран**; возможно отсечение по режиму/записи/состоянию сенсора. Runtime-эффект не проверялся.
2. `[Статически]` Разметка handler'ов по Capstone-окну может обрываться на встроенных литеральных пулах (например `RCVASwitchSet`: sweep останавливается на `0x1564d4`); такие места (`stm`-пары, RAM-ячейки) прочитаны вручную по objdump и отмечены в evidence (`manual: true`).
3. `[ГИПОТЕЗА]` `c143450c` — «remote-control session active»: SET найден ровно один — `0x162ef8: mov r0,#1; strb r0,[r4,#0x10]` в case `RCStartRemoteCtl`; CLEAR — `0x162868`, `0x162730`, `0x162654 (strh #16)`. Альтернативное прочтение (флаг иного режима) не исключено.
4. `[Статически]` `RCStopRemoteCtl` идёт в ту же case `0x162750` с другим `value` (`[0xc09c1cfc]=0xd5cb0`), и ветка `cmp r0,#1; bne 0x162870` выглядит как «ошибка»; как именно stop отрабатывает — не доказано (в приложениях его ответ игнорируется).
5. `[Не проверено]` Наличие HTTP-сервера как такового: цепочка `0x14e3ac → 0x14f47c → 0x14f594` и URL-декодер подтверждены, но регистрация URI-обработчика и точное место формирования 404-HTML в серверной state-machine (`0x412xxx`) в этом проходе не прослежены до конца; механизм 404 доказан со стороны отправителя ответа (`0x151028`).
6. `[Проверено на камере: нет]` Ничего из §3/§5 не проверено на устройстве этим агентом; эмпирические ссылки — на прошлые живые тесты владельца (июль 2026, прошивка `3.2-int`), это чужое наблюдение, а не моё.

## 9. Evidence и воспроизведение

```sh
python3 open-firmware/evidence/rea-rcapi-first-pass.py     # exit 0, пишет evidence/rea-rcapi-first-pass.json
arm-none-eabi-objdump -D --start-address=0x155a08 --stop-address=0x155a70 /tmp/m1elf/text.elf   # RCISOSet
arm-none-eabi-objdump -D --start-address=0x15641c --stop-address=0x156484 /tmp/m1elf/text.elf   # RCVideoFormatSet
arm-none-eabi-objdump -D --start-address=0x15674c --stop-address=0x156978 /tmp/m1elf/text.elf   # роутер
arm-none-eabi-objdump -D --start-address=0x151020 --stop-address=0x151050 /tmp/m1elf/text.elf   # маппинг 404
```
