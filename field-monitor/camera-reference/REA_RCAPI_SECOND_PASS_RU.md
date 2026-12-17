# REA RC API, проход 2: независимая перепроверка и разбор приложения владельца

Дата: 2026-10-24, Europe/Belgrade. Роль: второй независимый исследователь (`task-5`, проход 2).
Входы — только чтение: `derived/trusted/{text,rodata,data}.decompressed` (SHA-256 сверены заново), прошлые evidence-файлы `evidence/http-typed-dispatch-v2.json`, `evidence/http-low-type-map-v2.json`, исходники приложений в `../` (вне репозитория `open-firmware`).
Метод: GNU `arm-none-eabi-objdump -D/-s` 2.46.1 как **второй независимый декодер** (окна по VMA) + структурное сравнение с Capstone 5.0.7; кросс-сверка с ранее опубликованными evidence; чтение исходников приложений.
Камера недоступна: всё новое — `[Статически]`; `[Проверено на камере: нет]`.
Evidence: [`evidence/rea-rcapi-second-pass.json`](../evidence/rea-rcapi-second-pass.json) (скрипт [`evidence/rea-rcapi-second-pass.py`](../evidence/rea-rcapi-second-pass.py), exit 0, **28 проверок, 0 расхождений**) и [`evidence/rea-rcapi-apps.json`](../evidence/rea-rcapi-apps.json).
Ссылка на проход 1: [REA_RCAPI_FIRST_PASS_RU.md](REA_RCAPI_FIRST_PASS_RU.md).

---

## 1. Итог перепроверки (28/28, 0 расхождений)

`[Статически]` Все проверки pass 2 — зелёные (`evidence/rea-rcapi-second-pass.json`):

| # | Проверка | Результат |
|---:|---|---|
| 1 | 45 пар `{name,name_ptr,handler,байты}` совпадают с `evidence/http-typed-dispatch-v2.json` (независимый прошлый аудит) | OK |
| 2 | 12 «верхних» emitter'ов (`type>0x12`): `type` и `case_target` совпадают | OK |
| 3 | 12 окон `type_setter` перечитаны из `.text` побайтово — те же 4 байта | OK |
| 4 | 19 «нижних» case: имя/handler/case совпадают; case пересчитан из моей таблицы `0x6b8304` | OK |
| 5–20 | 16 окон objdump: роутер (3 окна), оба диспетчера, 404-механизм + сеттер флага, URL-путь, `RCStart`-флаг, case `0x162750`, `RCVideoFormatSet`, `RCISOSet`, case'ы ISO/EV/shutter, `RCVASwitchSet`-хвост, `0x15dd0c`, `0x15c5bc` | OK |
| 21–25 | `.rodata`/`.data` через `objdump -s`: `0x6b86ac` (первые 2 пары), `0x6b87ec` (пара #40 = `0x6b866c`/`0x15641c`), `0x6b8304` (первые case-слова), `0x833044` (первые case-слова), `0xc09c2888` = заголовок словаря ISO `{id=9,count=10}` | OK |
| 26–27 | словари значений: ISO (`Auto,100…25600`) и 13 видеоформатов — перечитаны из `.data` заново | OK |
| 28 | все каналы настроек присутствуют в 57-байтовой таблице применяющего слоя `0x6b90bc` | OK |

Примечание к инструменту `[Статически]`: GNU objdump 2.46.1 на этом хосте печатает `BLX`-регистр как `msr SP_hyp, …` — в проверках окон такие инструкции принимаются как `blx` (это известный дефект binutils, а не расхождение декодеров). Сравнение операндов — структурное (мнемоника + числовые операнды с учётом знака), а не по строке.

**Что это доказывает и что нет.** Совпадение двух независимых декодеров и трёх независимых наборов evidence (мой pass 1, `http-typed-dispatch-v2`, `http-low-type-map-v2`) снимает риск ошибки декодирования в опорных точках. Это **не** доказывает runtime-поведение: см. §6.

## 2. Уточнение, добытое в проходе 2: применяющий слой

`[Статически]` Найдено звено между case и «реальным эффектом»: `0x15dd0c(channel, value)` → `0x15c5bc(channel, −1)`. Вход `0x15c5bc`:
```
15c5bc push {r4,r5,r6,r7,sl,lr}; sub sp,#0x278
15c5d0 ldr r0,[0x15d348]=0x6b9048
15c5d8 add r0,r0,#0x74        ; таблица ключей 0x6b90bc
15c5e0 mov r1,#0x39           ; 57 каналов
15c5e4 bl 0x18e764            ; бинарный поиск по БАЙТОВЫМ ключам (ldrb/ldrh)
15c5e8 ldr r1,[0x15d34c]=0x15c5f4
15c5ec bl 0x365e38            ; прибавить halfword-смещение
15c5f0 mov pc,r0              ; переход на per-channel обработчик
```
`[Статически]` Таблица ключей `0x6b90bc`: 57 **отсортированных** байт `01,02,03,…,10,12,13,14,…,18,19,1a,1b,1c,1e,21,22,26,27,28,2a,2b,2c,2d,64,65,66,67,69,6a,6b,6c,6d,6e,6f,71,72,79,7a,7c,7d,7e,7f,80`.
`[Статически]` **Все каналы, которые используют сеттеры, есть в этой таблице**: ISO=5, ImageQuality=2, Aspect=3, EIS=7, Metering=0x10, EV=0x12, Shutter=0x13, Fnumber=0x14, WB=0x18, Drive-варианты=0x27/0x64, DShootCnt=0x28, VASwitch=0x2a, VAVol=0x2b, VANR=0x2c, VideoFormat=0x66, ColorMode=0x69. Положительный контроль: 57 ключей отсортированы и уникальны, что соответствует алгоритму `0x18e764`.

`[ГИПОТЕЗА]` Значит, у каждой настройки есть **свой** обработчик применения (адреса вида `0x41e94, 0x41f04, 0x41f6c, 0x41fd8, 0x43588, 0x42058, 0x420c4, …`), и именно там могут быть отсечения по режиму/записи. Вход `0x15c5bc` режимных проверок не содержит. Полный разбор 57 per-channel обработчиков — вне объёма двух проходов; это главная оставшаяся граница (§6).

## 3. Кросс-сверка с прошлыми проходами и найденные уточнения

`[Статически]` Сверка с [восемьдесят третьим](DIALOG_1D00_HTTP_TYPED_CASES_EIGHTY_THIRD_PASS_RU.md) и [восемьдесят седьмым](DIALOG_1D00_HTTP_LOW_TYPES_EIGHTY_SEVENTH_PASS_RU.md) проходами: 12 верхних case и 19 нижних совпали **точно**, включая `type` и адреса целей. Значит, «34 из 45» прошлых проходов теперь расширены до **45 из 45** по `type`: недостающие 11 имён разобраны в проходе 1 (§3): `RCFNSet=0x1a`, `RCWBSet=0x1e`, `RCDoFocus=0x21`, `RCDoShooting=0x22`, `RCMFAdjust=0x23`, `RCDShootCntSet=0x24`, `RCVASwitchSet=0x26`, `RCVAVolSet=0x27`, `RCVANoiseReduceSet=0x28`, `RCEisSwitchSet=0x29`, `RCCancelShooting/1` — единственные, что не проходят через типовой диспетчер (собирают ответ сами; см. ниже).

`[Статически]` Три уточнения к прежним отчётам:
1. **`RCCancelShooting` (`0x155e1c`) и `RCCancelShooting1` (`0x155f28`)** в диспетчер `type` не выходят: обе строят ответ сами (`0x1633cc/0x157284/0x156c40`, коды `0xc8/0x24`, отправка через `0x192b48`/`0x150fcc`). Это не «неизвестный type», а отдельный маршрут.
2. **`RAWJ-S/M/L` в прошивке есть** (словарь id 4): `JPG-S, JPG-M, JPG-L, RAW, RAWJ-S, RAWJ-M, RAWJ-L`. Старое утверждение «RAW+JPG не найдено» относится к попытке искать строку `RAW+JPG`, а не к фактическому словарю — уточнение к [FOUNDATION_REVALIDATION_RU.md](FOUNDATION_REVALIDATION_RU.md) A15-L60.
3. **`Fluorescent` в WB действительно нет**: словарь id 13 = `Auto, Sunny, Shadow, Cloudy, Incandescent, CWB`. Зато есть `CWB` (custom WB), а числовая ветка `2000…11500` (словарь id 10) в этом проходе к `RCWBSet` не привязана — `[ГИПОТЕЗА]`, что она используется потребителем `CWB` (обработчик `0x155b44` ищет по словарю id 13, а числовые значения разбирает отдельно через `0x1623f0/0xf348`).

`[Статически]` Ограничение записи 11 (`ColorMode`): `count=6`, но 6-й указатель = `0x0`; фактически доступны 5 стилей — совпадает с тем, что показывают приложения.

## 4. (d) Приложение владельца: кто это, чем шлёт и как решён 404

`[Статически, чтение исходников приложений]` В окружении найдены и проверены четыре кандидата:

| Проект | Что это | Шлёт настройки? | Транспорт/сессия |
|---|---|---|---|
| `../yi-m1-ios` (Swift: `YiM1Monitor` + `YiM1Core`) | iOS/macOS-приложение | **Да**, полный каталог 18 настроек | `HTTPClient.swift:4`: `GET http://192.168.0.10/?data=<json>`; `:76` `httpMaximumConnectionsPerHost = 1`; `:44–52` успех = HTTP 200 + `{"code":200}`; `CameraSession` шлёт `RCStartRemoteCtl` при подключении |
| `../yi-m1-remote-control` (Python/macOS) | эталонное приложение + probe-скрипты | **Да** | `app/camera_session.py:303` (и 531/629/722) тот же URL; `:426` `RCStartRemoteCtl`; `:507` `RCStopRemoteCtl`; один поток/очередь |
| `~/Documents/yi-m1-field-monitor` (Qt/eglfs) | полевой монитор — «железка» владельца | **Да**, все 18 | `app/monitor/CameraControl.cpp:318–340` `setSetting` → `data={"command":cmd,"<param>":"<value>"}`; `:231/:243` `RCStartRemoteCtl`; `:157` `RCStopRemoteCtl`; каталог — `app/monitor/Settings.h` (18 `Item`, сгенерированы из iOS-каталога) |
| `~/Documents/camera monitor android` | пустая папка | — | — |

`[Статически]` **Отдельной папки `yi-m1-monitor` в `~/Documents` нет.** `yi-m1-field-monitor/README.md` прямо говорит, что это продолжение апстрим-проекта `github.com/echeetah/yi-m1-monitor`; локально живёт только field-monitor. Других деревьев исходников с `RCISOSet` вне этих трёх проектов не найдено (read-only grep по `Documents`).

`[Статически]` **Ключи параметров в приложениях совпадают с моей побайтовой выборкой из прошивки — 3-я независимая сверка** (`CameraSettings.swift:64–296` / `SettingCatalog.swift:17`): `RCSwitchDialMode/DialMode`, `RCMeteringModeSet/MeteringMode`, `RCFocusModeSet/FocusMode`, `RCVideoFormatSet/Resolution`, `RCEisSwitchSet/Operate`, `RCVAVolSet/Vol`, `RCImageQualitySet/ImageQuality`, `RCImageAspect/ImageAspect`, `RCFileFormatSet/FileFormat`, `RCDriveModeSet/DriveMode`, `RCFNSet/Fnumber`, `RCShutterSpeedSet/ShutterSpeed`, `RCEVSet/EV`, `RCISOSet/ISO`, `RCWBSet/WB`, `RCChooseColorMode/ColorMode`; `RCVASwitchSet/RCVANoiseReduceSet → Operate` заданы в `SettingCatalog` явно.

`[Статически, по документации владельца]` **Как решён `RCVideoFormatSet` 404 — на уровне приложения, а не прошивки:**
1. Причина 404: команда без правильного параметра даёт тот же HTTP 404, что и несуществующая команда (эмпирически доказано владельцем в одной сессии: `RCISOSet+ISO → 200`, `RCISOSet` без параметра → `404`, `fable research/live-testing-findings.md` §7). Годами перебирали ключи `VideoFormat/Value/Mode`.
2. Правильный ключ — `Resolution`, значения — из словаря id 14; найдено декомпиляцией handler'а `0x0015641c` (совпадает с моим `0x15641c`) и подтверждено на живой камере: `FHD_24` vs `FHD_30` доказаны `ffprobe` (23.976 vs 29.97 fps, 96 vs 120 кадров) — `fable research/rcvideoformatset-solved.md`.
3. Там же закрыты «мёртвые» соседи: `RCEisSwitchSet/RCVASwitchSet/RCVANoiseReduceSet → Operate ON/OFF`, `RCVAVolSet → Vol 0..100`, `RCMFAdjust → Operation NearF/NearS/FarF/FarS`; всё подтверждено метаданными live view.
4. Отдельный app-level баг (iOS): `JSONSerialization` экранирует `/` как `\/`, а встроенный JSON-парсер камеры это не разэкранирует → пути файлов не совпадали (исправлено 2026-07-08, `HTTPClient.swift`).

`[Статически, хронология]` Раздел §11 в `live-testing-findings.md` («сменить формат нельзя») — **устаревший**: он от 2026-07-07, до находки ключа `Resolution` (2026-07-24). Его собственный заголовок в `const_http_cmd.py` и `rcvideoformatset-solved.md` это отменяют. Мой статический разбор (handler есть, ключ `Resolution`, dictionary id 14) согласуется именно с новой версией.

## 5. (e) Главный вывод: закрывает ли Патч B задачу владельца

**Нет, Патч B сам по себе — нет; но вместе с любым из трёх приложений владельца — да, за вычетами уровня сенсора/режима.**

`[Статически]` Патч B (`0x14f9c4: bl 0x1862fc → bl 0x14fe54`) снимает **только consent-гейт BLE-пары** (см. [REA_0X1D00_PATCH_SPEC_RU.md](REA_0X1D00_PATCH_SPEC_RU.md) §4). Он ничего не делает с HTTP: ни с роутером `0x15674c`, ни с таблицей 45 имён, ни с 404-механизмом. После успешной пары и Wi-Fi смена ISO/EV/формата идёт **не через BLE**, а через HTTP `GET /?data=…`, и этот путь в прошивке полностью есть:

* в роутере нет аутентификации/сессии; единственные ворота — байт `c143450c` (при `0` диспетчеризация свободна, при `1` нужен свободный лок `c15535c8`) и лок «одна команда за раз» (`{"code":1515,"rc only one"}`);
* `RCStartRemoteCtl` **статически не обязателен** для сеттеров (dispatch разрешён и при `c143450c==0`), но практически нужен: приложения шлют его первым, и он переводит камеру в режим, где экран блокируется;
* 404 — это app-level ошибка (неверный/отсутствующий ключ параметра), а не отсутствие handler'а.

### (i) Команды с подтверждёнными handler'ами и достижимостью

`[Статически]` Handler есть у **всех 45** имён таблицы `0x6b86ac`; маршрут «JSON → `command` → handler → case → `0x15dd0c`» восстановлен и перепроверен двумя декодерами. Каналы применения всех 18 сеттеров присутствуют в таблице `0x6b90bc`.
`[Эмпирически, по документации владельца (июль 2026, 3.2-int)]` Живыми тестами подтверждены: `RCStartRemoteCtl`, `RCStopRemoteCtl`, `RCISOSet` (реально применился, метаданные), `RCVideoFormatSet` (`FHD_24`/`FHD_30`/`4K_30`, `ffprobe`), `RCChooseColorMode` (BW-видео), `RCEisSwitchSet`, `RCVASwitchSet`, `RCVANoiseReduceSet`, `RCVAVolSet`, `RCMFAdjust` (принят), `VideoRecordingStart`/`VideoRecordingStop` (реальный MP4 на карте), `GetCameraStatus`, `GetFileList`, `GetFile`, `DeleteFile` (используются приложениями).

### (ii) Handler есть, но предусловия неизвестны (нужна проверка на камере)

`[ГИПОТЕЗА]` (по каждому пункту handler/case подтверждены статически, но ни режимные проверки per-channel обработчиков `0x15c5bc`, ни runtime-значения не измерены):
* все 18 сеттеров в части **применения**: возможны clamp/игнор по режиму (`Auto/P/A/S/M/Scene`) и по состоянию записи; `0x15c5bc` — 57-канальный switch, его per-channel тела не разобраны;
* `RCFNSet` — без электронного объектива (владелец: объектив не опознаётся) эффекта, вероятно, нет; значения диафрагмы зависят от объектива;
* `RCSwitchDialMode` — идёт не через `0x15dd0c`, а через GUI-очередь (`0x14deec` код `0x63`), т.е. может зависеть от состояния экрана;
* `RCDoFocus` (параметры `Mode`/`Posx`/`Posy`), `RCDoShooting`, `RCCancelShooting(1)`, `RCDShootCntSet` — сессионные действия, зависят от live-view/съёмки; `RCDoFocus`/`RCDoShooting` проверяют `0x14e6c8()`;
* `StartMovieStream` (`path`+`ViewSize`+`FrameRate`, иначе ошибка)/`PauseMovieStream`/`ResumeMovieStream`/`StopMovieStream`/`ChangeCurrentFrame` — по прошлым живым наблюдениям отвечают 200, но на UDP-поток/запись не влияют; окончательно не закрыто;
* `UpdateFW`/`UpdateLenFW`/`UploadML`/`DeleteMLFile`/`GetMLFileList`/`CloseAP` — опасные/сервисные, статически разобраны, но не тестировались и не рекомендуются.

### (iii) Чего нет / что не принимается

`[Статически]` Из 45 имён таблицы **ни одно не отсутствует**. «Мёртвых» команд в прошивке нет — были неверные ключи.
`[Статически + эмпирика владельца]` Ограничения значений и эффекта:
* значения вне словаря → handler возвращает `-1` → HTTP 404: например `ISO=51200`, `Resolution=2K_24/2K_60` (их нет в id 14), `WB=Fluorescent` (нет в id 13), 6-й `ColorMode` (нулевой указатель);
* приняты парсером, но **откатываются железом**: `4K_24`, `4K_30_LOW` (а также `1920_24`, `2880_24`) — камера возвращается к `4K_30` (`rcvideoformatset-solved.md`, коррекция 2026-07-24); на 4K реально работает только `4K_30`;
* отдельных команд для битрейта/профиля кодека, HDMI-выхода, управления кропом сенсора, ручного управления экспозицией сверх `ISO/EV/Shutter/Fnumber` в таблице нет.

### (iv) Минимальный список проверок на камере после подключения

1. Пара BLE завершается без экрана (Патч B), телефон получает `SSID`/пароль; камера поднимает AP.
2. `GET http://192.168.0.10/?data={"command":"GetCameraStatus"}` → HTTP 200 и `{"code":200,…}` (связность + формат URL с `?data=`).
3. `{"command":"RCStartRemoteCtl"}` → `{"code":200}`; экран камеры блокируется (косвенное подтверждение `c143450c=1`).
4. `{"command":"RCISOSet","ISO":"800"}` → 200; значение проверить **по метаданным live view** (`ISOSetting`) и, обязательно, **в записи** — до старта записи live view показывает собственную автоэкспозицию (наблюдение владельца §12).
5. `{"command":"RCVideoFormatSet","Resolution":"FHD_24"}` → 200; метаданные `VideoFormat=FHD_24`; затем записать 4 с и `ffprobe`: `r_frame_rate ≈ 23.976`, кадров ≈ 96/4 с. Это решающий тест «настройка реально применилась, а не 200».
6. Повторить п.5 для `4K_30` (эталон) и `4K_24`/`4K_30_LOW` — ожидается откат на `4K_30`.
7. `RCEVSet/RCShutterSpeedSet/RCMeteringModeSet/RCFocusModeSet` — по метаданным (`EV`, `ShutterSpeed`, `MeteringMode`, `FocusMode`); проверить, не клампятся ли в `Auto`/`Scene`.
8. `RCChooseColorMode(NaturalBW)` + запись → файл должен быть ч/б (это уже подтверждено владельцем; повторить как регресс).
9. `RCEisSwitchSet/RCVASwitchSet/RCVANoiseReduceSet` = `{"Operate":"ON"/"OFF"}`, `RCVAVolSet` = `{"Vol":"50"}` → метаданные `VideoEis/VASwitch/VANR/VAVol`.
10. Конкурентность: два одновременных запроса → ожидать `{"code":1515,"data":"rc only one"}` (лок `c15535c8`); проверить, что после ответа лок освобождается и следующая команда проходит.
11. `RCStopRemoteCtl` → ожидать 200; отдельно проверить, действительно ли он завершает сессию (статически ветка stop выглядит как error-path `0x162870`, ответ в приложениях игнорируется — см. §6).
12. 404-контроль: `{"command":"RCISOSet"}` без параметра → 404 (ожидаемо); `{"command":"Nonsense"}` → 404 (тот же).
13. После неудачных команд — что происходит с локом/сессией (не залипает ли `c15535c8`): повторная валидная команда должна пройти.

## 6. Критика собственного вывода (проход 2)

1. `[Статически]` «0 расхождений» — это согласованность **декодеров и прежних evidence**, а не истина о железе: все три источника читают одни и те же байты. Ошибка в модели `derived/trusted/*` (LZSS-декодер) не исключается ни одним из них — она наследуется всеми.
2. `[Статически]` Применяющий слой `0x15c5bc` (57 каналов, per-channel функции `0x41e94…`) **не разобран**; вывод «каналы есть» не означает «значение применится в любом режиме». Это главная незакрытая граница обоих проходов.
3. `[ГИПОТЕЗА]` Семантика `c143450c` как «RC-сессия активна» опирается на единственный SET `0x162ef8` в case `RCStartRemoteCtl` и два CLEAR; альтернативные трактовки не исключены.
4. `[Статически]` Ветка `RCStopRemoteCtl` в case `0x162750` (значение `[0xc09c1cfc]=0xd5cb0` ≠ 0 → путь `0x162870`, похожий на ошибку) не объяснена; в приложениях её ответ игнорируется, поэтому живой тест «стоп работает?» не противоречит статике, но и не подтверждает её.
5. `[Статически]` Классификация (i)/(ii)/(iii) смешивает **мой статический** уровень доказательства и **эмпирику владельца** из его документов; эмпирические пункты помечены отдельно и мной не перепроверены на устройстве.
6. `[Проверено на камере: нет]` Ни одна команда этим агентом не отправлялась; команда-специфичные эффекты (ISO в записи, откат 4K_24) — чужое наблюдение (июль 2026, 3.2-int).

## 7. Воспроизведение

```sh
python3 evidence/rea-rcapi-first-pass.py      # 45 пар, таблицы, словари, handler-map → evidence/rea-rcapi-first-pass.json
python3 evidence/rea-rcapi-second-pass.py     # 28 проверок, 0 расхождений → evidence/rea-rcapi-second-pass.json
arm-none-eabi-objdump -D --start-address=0x15dd0c --stop-address=0x15dd30 /tmp/m1elf/text.elf   # setter -> 0x15c5bc
arm-none-eabi-objdump -D --start-address=0x15c5bc --stop-address=0x15c5f0 /tmp/m1elf/text.elf   # 57-channel switch
arm-none-eabi-objdump -D --start-address=0x151028 --stop-address=0x15103c /tmp/m1elf/text.elf   # 404 vs 200
```
Аппаратных SHA: `derived/trusted/MANIFEST.json` (`.text d4473ea2…`, `.rodata 128e19ea…`, `.data 0938ef22…`).
Приложения — только чтение: `yi-m1-ios`, `yi-m1-remote-control`, `~/Documents/yi-m1-field-monitor`; в них ничего не менялось.
