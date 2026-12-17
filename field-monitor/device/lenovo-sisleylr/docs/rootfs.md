# Постоянная корневая система

Развёрнута 27 июля на раздел `system`.

## Что и где

| | |
|---|---|
| Раздел | `mmcblk1p26` под mainline (`mmcblk0p26` в TWRP), 1983 МБ |
| Файловая система | ext4, метка `rootfs` |
| Занято | 433 МБ из 1.9 ГБ |
| Дистрибутив | Alpine 3.21.0, 159 пакетов, OpenRC (54 службы) |

## Состав

| Назначение | Пакеты |
|---|---|
| Графика | `mesa-dri-gallium` (`msm_dri.so` → freedreno), `mesa-egl`, `mesa-gbm`, `mesa-gles`, `libdrm` |
| Qt | `qt6-qtbase`, `qt6-qtbase-x11`, `qt6-qtdeclarative` |
| Доступ | `dnsmasq` (DHCP), `busybox-extras` (telnetd), `i2c-tools` |
| Прошивки | GPU (`a300_pm4/pfp`), Wi-Fi (`wcnss.*` + калибровка) |

**Плагин `eglfs` лежит в `qt6-qtbase-x11`** — вопреки названию. Там же
`libqeglfs-kms-integration.so` для вывода в KMS/DRM и плагины `evdev` для тачскрина.

## Как загружается

Initramfs выступает переходником: ищет `/dev/mmcblk1p26`, монтирует и передаёт
управление через `switch_root`. Если раздел недоступен или на нём нет `/sbin/init` —
остаётся сам и поднимает сеть с telnet, чтобы было откуда чинить.

Такая подстраховка стоит 8 МБ в образе и снимает риск остаться без доступа при
испорченной корневой системе.

## Настроено

- служба `usbnet` в автозапуске: поднимает `usb0`, раздаёт DHCP в диапазоне
  `172.16.42.10–20`, открывает telnet;
- `/etc/fstab` с корнем на разделе;
- переменные Qt в `/etc/profile.d/qt-eglfs.sh`: `QT_QPA_PLATFORM=eglfs`,
  `QT_QPA_EGLFS_INTEGRATION=eglfs_kms`, конфигурация KMS в `/etc/qt-kms.json`;
- пароль root пустой (стенд, не прибор — поменять перед выпуском).

## Известное ограничение

`apk` не может ставить новые пакеты: у аппарата нет выхода в интернет.

Два пути, когда понадобится: раздать интернет через USB-соединение с мака (пара правил
маршрутизации) либо собирать пакеты на Raspberry Pi и переносить файлами.

## Как пересобрать

```sh
ssh pi5 'cd ~/build/rootfs && sudo tar czf ~/build/rootfs.tar.gz .'
scp pi5:~/build/rootfs.tar.gz build/out/
# из TWRP:
adb shell "mke2fs -t ext4 -L rootfs -m 0 /dev/block/mmcblk0p26"
adb shell "mkdir -p /mnt/root && mount -t ext4 /dev/block/mmcblk0p26 /mnt/root"
adb push build/out/rootfs.tar.gz /tmp/
adb shell "cd /mnt/root && tar xzf /tmp/rootfs.tar.gz && sync"
```

---

## Проверка графики: ускорение работает

27 июля, `app/tests/gltest.cpp` — минимальное приложение Qt, рисующее полосы
через `QOpenGLWindow`.

```
GL_VENDOR  : freedreno
GL_RENDERER: FD307
GL_VERSION : OpenGL ES 3.0 Mesa 24.2.8

кадров отрисовано: 1200 за 20 секунд = 60 к/с
```

Что этим доказано:

| | |
|---|---|
| `freedreno`, а не `llvmpipe` | отрисовка **аппаратная**, на GPU |
| `FD307` | Adreno 306/307 опознан правильно |
| **OpenGL ES 3.0** | выше, чем предполагавшийся ES 2.0 |
| 60 к/с устойчиво | двукратный запас к потоку камеры в 30 к/с |

Цепочка целиком: Qt → `eglfs` → KMS/DRM → Adreno → наш драйвер панели → экран.

Запуск:

```sh
QT_QPA_PLATFORM=eglfs QT_QPA_EGLFS_INTEGRATION=eglfs_kms ./gltest
```

### Среда сборки

Двоичные файлы для аппарата собираются **в Alpine**, а не на Debian: на Pi glibc, на
аппарате musl, и файлы несовместимы. Для этого на Pi развёрнут отдельный chroot
`~/build/alpine-dev` — копия корневой системы плюс `build-base`, `qt6-qtbase-dev`,
`cmake` (1.3 ГБ).

### Перенос файлов на аппарат

Через USB-сеть, а не telnet: передача 80 КБ по telnet в base64 занимала минуты,
по HTTP — мгновенно.

```sh
# на маке, из каталога с файлами:
python3 -m http.server 8000 --bind 172.16.42.20
# на аппарате:
wget http://172.16.42.20:8000/файл -O /root/файл
```
