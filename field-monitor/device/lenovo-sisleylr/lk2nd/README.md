# Запись об устройстве для lk2nd

## Файлы

- `msm8916-lenovo-sisleylr.dts` — запись об устройстве
- `lk2nd.img` — собранный образ (428 052 байта), **готов к записи**

## Куда класть в дереве lk2nd

```
lk2nd/device/dts/msm8916/msm8916-lenovo-sisleylr.dts
```

И зарегистрировать в `lk2nd/device/dts/msm8916/rules.mk`, в списке `QCDTBS`
(список явный, никакого автоподхвата по маске нет):

```make
	$(LOCAL_DIR)/msm8916-lenovo-sisleylr.dtb \
```

Сборка: `make TOOLCHAIN_PREFIX=arm-none-eabi- lk2nd-msm8916`

## Откуда взяты идентификаторы

Прочитаны из заводского device tree (dtb №4 в стоковом `boot.img`, model
`"Qualcomm Technologies, Inc. MSM 8916 MTP SISLEYL"`):

```dts
qcom,msm-id   = <0xce 0x00 0xf8 0x00 0xf9 0x00 0xfa 0x00>;
qcom,board-id = <0x08 0x51>;
```

`0xce` = 206 = MSM8916, `0x08` = `QCOM_BOARD_ID_MTP`, `0x51` = 81. Сходится с
`/sys/devices/soc0`: `hw_platform MTP`, `platform_subtype_id 81`.

## Проверка, что запись попала в образ

Разбор заголовка QCDT собранного `qcdt.img` (версия 2, шаг записи **24 байта** —
не 20, это частая ошибка при разборе):

```
записи с platform=206 (MSM8916), variant=8 (MTP):
  subtype=0, 1, 13, 19, 22, 30, 81 ← наша, 256
```

До добавления записи ближайшими были `subtype=0` (`msm8916-mtp`) и `1`
(`msm8916-mtp-smb1360`) — совпадения с нашим 81 не давал никто.

## Про имя

Заводское дерево объявляет `lenovo,sisleyl` (без `r`), а `ro.product.device` сообщает
`sisleylr`. Здесь и в mainline используется `sisleylr` — так называется наш `.dts`, и на
него ссылается `lk2nd,dtb-files`.

## Панель не описана намеренно

Заводской первичный загрузчик инициализирует OTM1284A сам и передаёт экран готовым, а
lk2nd подхватывает работающий кадровый буфер через `cont-splash`
(`lk2nd/display/cont-splash/target_display.c:54`). Своя конфигурация панели понадобится
только если это не сработает.
