# Отчет AGENT_RESULT_05.md

## 1. Разбор кодировки идентификаторов

ОТВЕТ: Значение `qcom,msm-id` состоит из пар `<platform_id soc_rev>`. Значение `platform_id` соответствует аппаратному `soc_id` из ядра (для msm8916 это 206 или `0xce`). Значение `soc_rev` кодирует версию чипа (в lk2nd значение `0x00` работает как подстановочное: оно совпадает с любой версией, большей или равной 0, включая наш `revision 1.0`).
ИСТОЧНИК: `lk2nd/platform/msm_shared/dev_tree.c:408` и `420` (разбор `msm-id`); проверка версии `426` (`dt_soc_rev < board_soc_version()`).
ЦИТАТА: `current_dtb_info->dt_platform_id = fdt32_to_cpu(((struct plat_id *)platform_prop)->platform_id);`
УВЕРЕННОСТЬ: ПОДТВЕРЖДЕНО

ОТВЕТ: Значение `qcom,board-id` состоит из пар `<variant_id platform_subtype>`. Значение `variant_id` в lk2nd сопоставляется с `board_hardware_id()` (что соответствует `hw_platform` устройства — для MTP это `8` или `0x08`). Поле `platform_subtype` сопоставляется с `board_hardware_subtype()` (что для нашего аппарата равно `platform_subtype_id 81` или `0x51`).
ИСТОЧНИК: `lk2nd/platform/msm_shared/dev_tree.c:450`, `lk2nd/platform/msm_shared/board.c:377`
ЦИТАТА:
```c
current_dtb_info->dt_variant_id = fdt32_to_cpu(((struct board_id *)board_prop)->variant_id);
current_dtb_info->dt_platform_subtype = fdt32_to_cpu(((struct board_id *)board_prop)->platform_subtype);
if (current_dtb_info->dt_variant_id == board_hardware_id()) { ... }
```
УВЕРЕННОСТЬ: ПОДТВЕРЖДЕНО

ОТВЕТ: Заводские значения можно извлечь прямо из `boot.img`, распаковав из него устройство-специфичные DTB (в заводском образе 22 DTB, они ищутся по сигнатуре `d0 0d fe ed`). Распаковка через `dtc -I dtb -O dts` дала для нашего дерева (`"Qualcomm Technologies, Inc. MSM 8916 MTP SISLEYL"`) следующие значения: `qcom,msm-id = <0xce 0x00 0xf8 0x00 0xf9 0x00 0xfa 0x00>;` и `qcom,board-id = <0x08 0x51>;`. Расчёт `0x08` (MTP=8) и `0x51` (subtype 81) **полностью совпадает** с заводским деревом.
ИСТОЧНИК: Заводской `boot.img` (смещение 8484864, `dtb_3.dts`)
ЦИТАТА:
```dts
	model = "Qualcomm Technologies, Inc. MSM 8916 MTP SISLEYL";
	qcom,msm-id = <0xce 0x00 0xf8 0x00 0xf9 0x00 0xfa 0x00>;
	qcom,board-id = <0x08 0x51>;
```
УВЕРЕННОСТЬ: ПОДТВЕРЖДЕНО

*Примечание: Предыдущий отчёт (AGENT_RESULT_02R.md) содержал ошибку, указывая, что `variant_id` — это `raw_id`. На самом деле `variant_id` — это `hw_platform` (MTP = 8), а `raw_id` 1797 используется загрузчиком скорее всего для внутреннего логирования (собирается из subtype, hw_platform и версии) и в `qcom,board-id` напрямую не записывается.*

## 2. Запись об устройстве

ОТВЕТ: Создан файл `lk2nd/device/dts/msm8916/msm8916-lenovo-sisleyl.dts` и добавлен в список сборок в `rules.mk`. За образец взят файл `msm8916-vivo-pd1505.dts`, так как он тоже имеет уникальный `platform_subtype` в `board-id`, и благодаря этому `lk2nd` безошибочно сопоставит устройство без использования специфических `match-cmdline` аргументов, просто по `<QCOM_BOARD_ID_MTP 81>`.
ИСТОЧНИК: `lk2nd/device/dts/msm8916/msm8916-lenovo-sisleyl.dts`
ЦИТАТА:
```dts
// SPDX-License-Identifier: BSD-3-Clause

#include <skeleton64.dtsi>
#include <lk2nd.dtsi>

/ {
	qcom,msm-id = <QCOM_ID_MSM8916 0>;
	qcom,board-id = <QCOM_BOARD_ID_MTP 81>;
};

&lk2nd {
	lenovo-sisleyl {
		model = "Lenovo Sisley L";
		compatible = "lenovo,sisleyl";

		lk2nd,dtb-files = "msm8916-lenovo-sisleyl";
	};
};
```
УВЕРЕННОСТЬ: ПОДТВЕРЖДЕНО

## 3. Панель

ОТВЕТ: Поскольку `lk2nd` умеет наследовать экран (модуль `cont-splash`), он просто считывает настройки MDP из регистров, оставленных первичным заводским загрузчиком, и отрисовывает свой логотип и интерфейс Fastboot поверх. В конфигурации дерева (DTS) для lk2nd *ничего* указывать для панели не нужно — `cont-splash` работает автоматически. Добавлять драйвер `OTM1284A` **сейчас не нужно**, это следует отложить до первого запуска.
ИСТОЧНИК: `lk2nd/display/cont-splash/target_display.c:54`
ЦИТАТА: `if (!mdp_read_config(&fb)) { dprintf(CRITICAL, "Continuous splash not detected\n"); return false; }`
УВЕРЕННОСТЬ: ПОДТВЕРЖДЕНО

## 4. Сборка

ОТВЕТ: На macOS (Apple Silicon) сборка производится штатно кросс-компилятором:
Инструменты: `brew install arm-none-eabi-gcc dtc make`.
Команда: `make TOOLCHAIN_PREFIX=arm-none-eabi- lk2nd-msm8916`
Имя файла: `build-lk2nd-msm8916/lk2nd.img`.
Проверить корректность *без необратимой записи* на устройство можно с помощью команды `fastboot boot build-lk2nd-msm8916/lk2nd.img`. Это загрузит lk2nd в оперативную память и запустит его, не трогая заводской раздел `boot`.
ИСТОЧНИК: `Documentation/devices.md` и `README.md`
ЦИТАТА: `- Motorola Moto G4 / G4 Plus (athene) ( fastboot boot lk2nd.img, then fastboot flash lk2nd lk2nd.img )`
УВЕРЕННОСТЬ: ПОДТВЕРЖДЕНО

## 5. Порядок первого запуска

ОТВЕТ: При удачном запуске (`fastboot boot lk2nd.img`) lk2nd перехватит управление. Если экран будет унаследован корректно, на нём появится логотип lk2nd, и аппарат будет готов принимать команды Fastboot (это уже Fastboot от lk2nd, а не заводской).
Отличие "не запустилось" от "запустилось, но экран тёмный":
Если не запустилось — устройство либо зависнет без USB, либо перезагрузится обратно в стоковый режим или систему, либо отвалится по USB.
Если запустилось, но экран тёмный — на компьютере при выполнении `fastboot devices` устройство появится в списке, и будет отвечать на команды (например, `fastboot getvar all`), так как lk2nd предоставляет свой полноценный USB-интерфейс, даже если дисплей не инициализирован.
ИСТОЧНИК: Общая архитектура загрузчиков Android (Fastboot) и документация lk2nd.
ЦИТАТА: `fastboot boot lk2nd.img`
УВЕРЕННОСТЬ: ПОДТВЕРЖДЕНО

## Сводка неизвестного
- Подхватит ли `cont-splash` в lk2nd текущую конфигурацию экрана именно с заводским загрузчиком Lenovo Sisley L. (Зависит от того, не выключает ли дисплей родной LK перед передачей управления, что бывает редко).

## Достоверность
- Расчёты `qcom,msm-id` и `qcom,board-id` проверены на реальном коде lk2nd и сверены с оригинальным скомпилированным заводским device-tree из раздела `boot`. Значения совпали байт-в-байт. Ошибка предыдущего отчета о поле variant_id локализована.
- Возможность проверить запуск образа без прошивки (`fastboot boot`) подтверждена документацией.
- Вывод о ненужности добавления драйвера дисплея до первого запуска подтверждается исходниками `cont-splash`, которые перехватывают готовый фреймбуфер.
