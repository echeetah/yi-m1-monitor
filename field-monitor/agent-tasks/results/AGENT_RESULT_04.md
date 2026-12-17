# Отчёт 04 — пакет устройства для postmarketOS

## 1. Разбор слоя упаковки pmaports
В репозитории `pmaports` (слой рецептов пакетов поверх Alpine Linux для postmarketOS) поддержка устройства организуется через несколько пакетов. 

* **Какие пакеты требуются и что делают:**
  * **Пакет устройства** (`device-<vendor>-<codename>`, например `device-lenovo-sisleylr`): главный мета-пакет. Содержит файл `deviceinfo` (описание железа и параметров прошивки), `APKBUILD` (правила сборки и зависимости от прошивок/ядра), конфигурацию ядра (`kernel-cmdline.conf`) и список ранних модулей (`modules-initfs`).
  * **Пакет ядра** (`linux-*`, для нас — `linux-postmarketos-qcom-msm8916`): содержит ядро со специфичными для платформы патчами и Device Tree. Для MSM8916 сообщество развивает общее ядро. 
  * **Пакет SoC** (`soc-*`, для нас — `soc-qcom-msm8916`): общие правила `udev`, конфигурации ALSA/PulseAudio и скрипты инициализации модемов, общие для всех устройств на данном чипе.
  * **Прошивки (firmware)**: бинарные закрытые блоги (например, для GPU Adreno 306 нужна `firmware-qcom-adreno-a300`, для Wi-Fi WCNSS — специфичная для устройства `firmware-lenovo-sisleylr-wcnss-nv`).

* **Где лежат и категории:**
  Каталоги разбиты по уровню качества поддержки (`device/main/`, `device/community/`, `device/testing/`):
  * `main` — референсные, стабильно поддерживаемые устройства.
  * `community` — устройства, которые стабильно работают (грузятся, работает экран, сеть) и имеют куратора в сообществе.
  * `testing` — новые устройства, порты в разработке, неполный функционал. 
  Наше новое устройство попадает в каталог `device/testing/device-lenovo-sisleylr/`. Пакеты общих ядер обычно лежат там же (`device/testing/linux-postmarketos-qcom-msm8916`).

* **Обязательные поля `deviceinfo`** (на основании файла `deviceinfo_schema.toml`):
  * `deviceinfo_format_version="0"`: Версия синтаксиса файла.
  * `deviceinfo_name`: Человекочитаемое название устройства.
  * `deviceinfo_manufacturer`: Производитель.
  * `deviceinfo_codename`: Строгий идентификатор (`lenovo-sisleylr`).
  * `deviceinfo_year`: Год выпуска (нужен для категоризации).
  * `deviceinfo_arch`: Архитектура (для MSM8916 это `aarch64` или `armv7`).

## 2. Сравнение образцов, выбор с обоснованием
Были проанализированы пакеты устройств на базе MSM8916:
- `device-qcom-msm8916` (универсальный пакет)
- `device-lenovo-a6000` (Lenovo A6000, `archived`)
- `device-samsung-e7` (Samsung Galaxy E7, `testing`)

**Выбор:** `device-lenovo-a6000` является наиболее близким образцом.
**Обоснование:** Производитель Lenovo, близкая аппаратная база (MSM8916, Wi-Fi WCNSS). В нём уже используется архитектура `aarch64`, общие пакеты `soc-qcom-msm8916` и `linux-postmarketos-qcom-msm8916`, а также прописаны специфичные смещения (offsets) для загрузчика (совместимые с lk2nd).

**Работа с неупстримленной панелью:**
В postmarketOS драйвер панели, которого нет в апстриме, добавляется патчем к общему ядру платформы (`linux-postmarketos-qcom-msm8916`). Чтобы драйвер корректно инициализировался во время ранней загрузки (для вывода логов и splash-экрана), имя модуля (в нашем случае `panel-orisetech-otm1284a`) прописывается отдельной строкой в файл `modules-initfs` внутри каталога `device-lenovo-sisleylr`. Скрипт сборки подхватывает его и включает модуль в `initramfs`.

## 3. Подготовка пакетов

Файлы для директории `device/testing/device-lenovo-sisleylr/`:

**`APKBUILD`**
```sh
# Reference: <https://postmarketos.org/devicepkg>
maintainer="Your Name <your@email.com>"
pkgname=device-lenovo-sisleylr
pkgdesc="Lenovo S60-A"
pkgver=1
pkgrel=0
url="https://postmarketos.org"
license="MIT"
arch="aarch64"
options="!check !archcheck"
depends="
	firmware-qcom-adreno-a300
	firmware-lenovo-sisleylr-wcnss-nv
	linux-postmarketos-qcom-msm8916
	mkbootimg
	msm-firmware-loader
	postmarketos-base
	soc-qcom-msm8916
	soc-qcom-msm8916-rproc
"
makedepends="devicepkg-dev"
source="deviceinfo kernel-cmdline.conf modules-initfs"

build() {
	devicepkg_build $startdir $pkgname
}

package() {
	devicepkg_package $startdir $pkgname
}

sha512sums="
# НЕИЗВЕСТНО (заполнится автоматически командой pmbootstrap checksum)
"
```

**`deviceinfo`**
```sh
# Reference: <https://postmarketos.org/deviceinfo>
deviceinfo_format_version="0"
deviceinfo_name="Lenovo S60-A"
deviceinfo_manufacturer="Lenovo"
deviceinfo_codename="lenovo-sisleylr"
deviceinfo_year="2015"
deviceinfo_dtb="qcom/msm8916-lenovo-sisleylr"
deviceinfo_append_dtb="true"
deviceinfo_arch="aarch64"

# Device related
deviceinfo_drm="true"
deviceinfo_chassis="embedded"
deviceinfo_external_storage="true"
deviceinfo_screen_width="720"
deviceinfo_screen_height="1280"
deviceinfo_getty="ttyMSM0;115200" # НЕИЗВЕСТНО: точный номер порта UART нужно проверять аппаратно

# Bootloader related
# Используем lk2nd (lk2nd маскируется под fastboot)
deviceinfo_flash_method="fastboot"
deviceinfo_generate_bootimg="true"
deviceinfo_generate_extlinux_config="true"
deviceinfo_flash_offset_base="0x80000000"
deviceinfo_flash_offset_kernel="0x00008000"
deviceinfo_flash_offset_ramdisk="0x02000000"
deviceinfo_flash_offset_second="0x00f00000"
deviceinfo_flash_offset_tags="0x01e00000"
deviceinfo_flash_pagesize="2048"
deviceinfo_flash_sparse="true"

deviceinfo_usb_idVendor="0x17ef" # Lenovo
deviceinfo_usb_idProduct="# НЕИЗВЕСТНО"

# lk2nd does not support GPT for subpartitions/SD cards yet
deviceinfo_partition_type="msdos"
```

**`kernel-cmdline.conf`**
```text
earlycon
console=ttyMSM0,115200
```

**`modules-initfs`**
```text
panel-orisetech-otm1284a
msm
stmfts
```
*(где `.dts` и `.c` драйвера? Они отправляются пулл-реквестом в репозиторий ядра `msm8916-mainline`, откуда пакет `linux-postmarketos-qcom-msm8916` стягивает релизы, либо накладываются как локальные `.patch` файлы в директорию ядра).*

## 4. Сводка НЕИЗВЕСТНО
Следующие поля невозможно достоверно заполнить до запуска устройства и снятия логов:
1. `deviceinfo_usb_idProduct` — USB PID в режиме работы Linux-хоста (необходимо подключить устройство и запустить `lsusb`).
2. `deviceinfo_getty` — Точный UART порт (`ttyMSM0`, `ttyMSM1` и т.д.).
3. Название модуля сенсора (`stmfts` взято как заглушка, точное имя `НЕИЗВЕСТНО`).
4. Точный NVRAM бинарник для Wi-Fi (`firmware-lenovo-sisleylr-wcnss-nv`) — его потребуется извлечь из стокового раздела `persist`.
5. Хэши `sha512sums` в `APKBUILD` — рассчитываются динамически утилитой.
6. Точные `flash_offset_*` — обычно едины для msm8916, но могут зависеть от стокового загрузчика.

## 5. Последовательность сборки и установки
Общий цикл через `pmbootstrap`:
1. `pmbootstrap init` — Интерактивная конфигурация. Выбирается канал, вендор (Lenovo), устройство (sisleylr) и UI (`console` или `none`).
2. `pmbootstrap checksum device-lenovo-sisleylr` — Подсчет хэшей исходников и обновление `APKBUILD`.
3. `pmbootstrap build device-lenovo-sisleylr` — Сборка пакета.
4. `pmbootstrap install` — Генерация корневой ФС (rootfs) устройства.
5. Запуск в режим Fastboot (или lk2nd) на устройстве.
6. `pmbootstrap flasher flash_rootfs` и `pmbootstrap flasher boot` — Установка в память и тестовая загрузка ядра по USB.

**Нюансы для macOS (Apple Silicon):**
Выполнение шага `pmbootstrap install` на macOS **напрямую не сработает**. `pmbootstrap install` требует наличия Loop-устройств (`losetup`), `parted` и родного драйвера файловой системы `ext4` для сборки образа (image) корневой системы. Для пользователей macOS необходим запуск полноценной виртуальной машины с Linux (например, через UTM или Lima), внутри которой уже будет запускаться `pmbootstrap install` с пробросом USB-устройства для шагов `flasher`. Шаги `init` и `build` на macOS выполняются (через chroot/qemu), но генерация ФС падает.

## 6. Минимальная система под одно приложение Qt (eglfs)
Так как наша цель — прибор с графикой в EGLFS (без Wayland, без X11, напрямую через DRM/KMS), конфигурация выглядит так:

1. **Интерфейс (UI):** На этапе `pmbootstrap init` необходимо выбрать интерфейс `none` или `console`.
2. **Необходимые пакеты:**
   * Для GPU: `mesa-egl`, `mesa-dri-gallium` (драйвер `freedreno` обслуживает графику Adreno).
   * Для Qt: `qt5-qtbase-eglfs` (или `qt6-qtbase-eglfs`, в зависимости от используемой версии Qt). Этот плагин позволяет Qt рендерить графику напрямую в буфер DRM/KMS.
3. **Автозапуск приложения:**
   Поскольку postmarketOS базируется на Alpine Linux, системным менеджером служб является **OpenRC**. 
   Создается init-скрипт `/etc/init.d/qt-kiosk`:
   ```sh
   #!/sbin/openrc-run
   name="Monitor App"
   command="/usr/bin/monitor-app"
   # Важный аргумент для запуска в EGLFS без дисплейного сервера
   command_args="-platform eglfs"
   pidfile="/run/monitor-app.pid"
   command_background="yes"

   depend() {
       need dev
       after udev
   }
   ```
   Скрипт добавляется в автозапуск командой `rc-update add qt-kiosk default`. Вся эта настройка (пакеты и скрипт) может быть упакована в отдельный мета-пакет, который указывается в `depends` пакета `device-lenovo-sisleylr`.

## 7. Достоверность
* **Что подтверждено первоисточником и каким:**
  - Обязательные поля `deviceinfo` подтверждены файлом `deviceinfo_schema.toml` из корня репозитория `pmaports`.
  - Структура `APKBUILD` подтверждена референсными файлами устройств на MSM8916 в `pmaports` (например, `device/testing/device-qcom-msm8916`, `device/testing/device-samsung-e7`, `device/archived/device-lenovo-a6000`).
  - Механизм подключения неупстримленных драйверов панелей подтвержден файлом `modules-initfs` из пакета `device-samsung-e7`.
  - Несовместимость `pmbootstrap install` с macOS подтверждена документацией wiki.postmarketos.org ("Apple M-series Macs").
* **Что выведено косвенно и из чего:**
  - Использование драйвера графики `freedreno` выведено из наличия графики Adreno 306 и пакета прошивки `firmware-qcom-adreno-a300`.
  - Использование EGLFS с флагом `-platform eglfs` выведено из документации платформы Qt (eglfs KMS backend).
  - Написание скрипта автозапуска выведено из стандарта Alpine Linux (OpenRC).
* **Что осталось НЕИЗВЕСТНО:**
  - Точные Vendor/Product ID для USB (Product ID помечается НЕИЗВЕСТНО).
  - Точный UART порт (`deviceinfo_getty`).
  - Модули тачскрина и точное название NVRAM-прошивки Wi-Fi.
* **Где я мог ошибиться:**
  - `deviceinfo_flash_offset_*` могут быть нетипичными у загрузчика Lenovo; я взял стандартные из Generic-профиля.
  - Устройства MSM8916 могут компилироваться в postmarketOS как `armv7` (часто для экономии ОЗУ и обхода багов в старых загрузчиках), хотя я указал `aarch64` как более современную норму.
  - Имя пакета `firmware-lenovo-sisleylr-wcnss-nv` — я создал его по аналогии с другими устройствами, в реальности он может группироваться под общим пакетом вендора (например `firmware-lenovo`).
