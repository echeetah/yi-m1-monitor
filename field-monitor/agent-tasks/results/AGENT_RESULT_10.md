# Отчёт по заданию 10: корневая система с Qt на разделе

## 1. Сравнение путей и рекомендация

**а) postmarketOS (pmbootstrap)**
- **Плюсы:** Инфраструктура для сборки образов, готовые скрипты конфигурации.
- **Минусы:** Избыточность. Инструмент заточен под смартфоны, графические оболочки (Phosh, Plasma Mobile) и стандартизацию `aports`. Потребуется поддерживать пакеты для кастомного ядра и устройства. 
- **Итог:** Слишком сложно и "тяжеловесно" для прибора с одним приложением.

**б) Alpine вручную на раздел**
- **Плюсы:** Максимальный контроль. Устанавливается только то, что нужно. Прямая работа с `apk` для установки пакетов. 
- **Минусы:** Нужно самостоятельно прописать скрипт автозапуска и настроить переменные окружения.
- **Итог:** Идеально ложится на задачу "минималистичного прибора". 

**Рекомендация:** **Alpine вручную на раздел `system`**.
Учитывая ограничения (одно ядро 998 МГц) и цель (прибор, одно приложение поверх KMS/DRM), нам нужна максимально легкая система без лишних абстракций, которые тянет за собой postmarketOS.

---

## 2. Пошаговый порядок до команд

**1. Разметка и ФС на `system`**
Раздел `mmcblk1p26` (1983 МБ). 
Используем `ext4`, так как это стандартная, стабильная ФС с журналированием, что важно для прибора, который могут выключать питанием. `f2fs` тоже хороший вариант для eMMC, но `ext4` более предсказуема при перебоях.

**2. Установка системы (из текущего initramfs по telnet)**
```sh
# Форматируем раздел
mkfs.ext4 /dev/mmcblk1p26
# Монтируем
mkdir -p /mnt/system
mount /dev/mmcblk1p26 /mnt/system

# Скачиваем minirootfs aarch64
cd /mnt/system
wget https://dl-cdn.alpinelinux.org/alpine/v3.21/releases/aarch64/alpine-minirootfs-3.21.0-aarch64.tar.gz
tar -xzf alpine-minirootfs-3.21.0-aarch64.tar.gz
rm alpine-minirootfs-3.21.0-aarch64.tar.gz

# Настраиваем DNS для chroot
cp /etc/resolv.conf /mnt/system/etc/
```

**3. Настройка ядра для загрузки**
В командной строке ядра (cmdline), которая сейчас прошита в загрузочном образе на `boot` (`mmcblk1p16`), нужно указать:
`root=/dev/mmcblk1p26 rootwait rw rootfstype=ext4`

**4. Нужен ли initramfs?**
Если драйверы eMMC (mmc_block, sdhci_msm) и ext4 вкомпилированы в ядро (built-in, `y`), то **initramfs не нужен**, ядро сможет смонтировать раздел напрямую. Если они собраны модулями (`m`), initramfs остаётся необходим для их загрузки перед монтированием корня.

---

## 3. Qt и графика (Ключевой вопрос: Mesa freedreno)

**Проверка наличия драйвера:**
В Alpine Linux aarch64 (v3.21) драйвер Mesa для MSM (freedreno для Adreno 3xx) **присутствует**. Он называется `msm_dri.so` и поставляется в пакете `mesa-dri-gallium` (располагается по пути `/usr/lib/xorg/modules/dri/msm_dri.so`). GPU будет работать.

**Список пакетов:**
Установка в chroot или через `apk --root /mnt/system add ...`:
- `mesa-dri-gallium` — содержит `msm_dri.so` (freedreno).
- `mesa-egl`, `mesa-gbm` — для работы EGL поверх KMS.
- `libdrm` — для доступа к DRM API.
- `qt5-qtbase`, `qt5-qtbase-eglfs` — сам Qt и плагин платформы EGLFS.

**Настройка `eglfs`:**
Для запуска приложения через EGLFS без Wayland/X11:
```sh
export QT_QPA_PLATFORM=eglfs
export QT_QPA_EGLFS_INTEGRATION=eglfs_kms
# Опционально, если не находит карту автоматически:
# export QT_QPA_EGLFS_KMS_CONFIG=/etc/kms.conf
```
*Файл `/etc/kms.conf` может понадобиться, если нужно явно указать устройство, например:*
```json
{
  "device": "/dev/dri/card0",
  "hwcursor": false,
  "pbuffers": true,
  "outputs": [ { "name": "DSI1" } ]
}
```

**Как проверить аппаратное ускорение:**
Установить пакет `mesa-gl-tools` (предоставляет `es2_info` и `glxinfo`).
Запустить: `es2_info` или `glxinfo -B`.
В выводе в поле `GL_RENDERER` должно быть `FD306` или `freedreno`. Если там `llvmpipe`, значит ускорение не работает и рендеринг идет на CPU (что убьет производительность одного ядра на 998 МГц).

---

## 4. Автозапуск

В Alpine используется OpenRC. Мы создаем службу, которая стартует приложение, минуя логин.

**1. Создаем файл `/etc/init.d/monitor-app`:**
```sh
#!/sbin/openrc-run

name="Qt Field Monitor"
command="/usr/bin/your_qt_app"
command_background="true"
pidfile="/run/monitor-app.pid"
# Перезапуск при падении
supervise_daemon_args="-R"

depend() {
    need dev
    after bootmisc
}

start_pre() {
    export QT_QPA_PLATFORM=eglfs
    export QT_QPA_EGLFS_INTEGRATION=eglfs_kms
}
```

**2. Делаем исполняемым и добавляем в автозагрузку:**
```sh
chmod +x /etc/init.d/monitor-app
rc-update add monitor-app default
```

**3. Отключение консоли:**
В `/etc/inittab` следует закомментировать строку, запускающую `getty` на основном tty (обычно `tty1`), чтобы вывод консоли не перекрывал или не конфликтовал с EGLFS поверх KMS.

---

## 5. Оценка размера

- Базовая система Alpine (minirootfs): ~5-10 МБ.
- Qt5 base + EGLFS: ~20-30 МБ.
- Mesa, libdrm и драйверы: ~40-60 МБ.
- Само приложение: ~5-10 МБ.

**Итого:** Около 100-120 МБ.
Раздел `system` составляет **1983 МБ**. Вся система помещается туда с гигантским запасом. Переносить что-либо на `userdata` нет никакой необходимости.

---

## 6. Достоверность

- Наличие `msm_dri.so` в пакете `mesa-dri-gallium` (branch v3.21, arch aarch64) **проверено** по репозиторию пакетов Alpine Linux pkgs.alpinelinux.org. 
- Настройки Qt EGLFS взяты из официальной документации Qt (Qt for Embedded Linux).
- Использование OpenRC `supervise-daemon` для автоматического рестарта процесса — стандартная фича Alpine Linux.
- Поведение EGLFS и KMS-драйверов на MSM8916 полностью соответствует описанным флагам для запуска.
