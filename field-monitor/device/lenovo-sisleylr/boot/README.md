# Как аппарат загружается сам

Цепочка: заводской aboot → lk2nd (раздел `boot`) → extlinux (раздел `cache`) →
наше ядро → initramfs → Alpine на разделе `system`.

## Почему так, а не проще

**lk2nd нужен ради четырёх ядер.** Заводской загрузчик не настраивает PSCI, и
ядро поднимает только CPU0. lk2nd правит дерево устройств так, что вторичные
ядра стартуют. Он же даёт `fastboot boot`, которого у заводского aboot нет.

**Загрузочные файлы лежат на `cache`, а не на `system`.** lk2nd монтирует
разделы своим драйвером ext2, который не понимает extents. Корневая ФС —
ext4 с extents (в суперблоке `incompat = 0x246`, бит `0x40`), и lk2nd её
прочитать не может: в журнале это выглядит как
`boot: Bootable file system not found`. Раздел `cache` (262 МиБ, ничего не
содержал) переформатирован в ext2 без extents:

    Filesystem features: ext_attr resize_inode dir_index filetype
                         sparse_super large_file

**Конфиг лежит в корне раздела.** lk2nd ищет строго
`<корень раздела>/extlinux/extlinux.conf`, а не `/boot/extlinux/...`
(`lk2nd/boot/extlinux.c`, `lk2nd_try_extlinux`). Абсолютные пути внутри конфига
разрешаются от корня раздела, поэтому `/boot/Image.gz` — это `/boot/Image.gz`
на разделе `cache`.

**`FDT` обязателен.** Без дерева lk2nd грузить отказывается: ему нужно его
исправить (`Neither fdt nor fdtdir is specified`).

## Собрать заново

    mkdir -p lkb/extlinux lkb/boot
    cp Image.gz initramfs.cpio.gz msm8916-lenovo-sisleylr.dtb lkb/boot/
    cp extlinux.conf lkb/extlinux/
    mke2fs -q -t ext2 -L lkboot -d lkb lkboot.img 22M
    # затем на аппарате: dd if=lkboot.img of=/dev/mmcblk0p30 bs=1M

Раздел `cache` — это `mmcblk0p30` под mainline и `wrp0p29` в нумерации lk2nd.

## Образ lk2nd

`../lk2nd/lk2nd-ours.img` — собран НАШИМ `build/mkbootimg.py`. Ключевое отличие
от образов, которые не грузились: настоящий ramdisk вместо однобайтовой
заглушки и ядро в gzip. Пишется в раздел `boot` (`mmcblk0p16`).

## Если аппарат не загружается

TWRP на разделе `recovery` не тронут. Через него:

    adb push build/out/monitor-boot.img /tmp/mb.img
    adb shell "dd if=/tmp/mb.img of=/dev/block/mmcblk0p16 bs=1M; sync"

Это вернёт прямую загрузку без lk2nd — на одном ядре, но рабочую.

## Службы в автозапуске (runlevel default)

| Служба | Зачем |
|---|---|
| `usbnet` | usb0, адрес 172.16.42.1, dnsmasq, telnetd — канал разработки |
| `cpufreq-perf` | регулятор `performance`; без него 19-20 мс на кадр вместо 8.8 |
| `yi-monitor` | само приложение, через `supervise-daemon` с перезапуском при падении |

Файлы служб — в `../rootfs/init.d/`. Приложение живёт в `/usr/local/bin/yi-monitor`,
журнал в `/var/log/yi-monitor.log`.

Перезапуск при падении проверен: `kill -9` по процессу, через несколько секунд
поднимается новый и выходит на те же 28 кадров в секунду.

## Замечание про USB-сеть на стороне Mac

macOS отказывается от DHCP раньше, чем аппарат успевает загрузиться (~40 с), и
больше не повторяет — интерфейс остаётся с адресом 169.254.x. Лечится один раз:

    sudo networksetup -setmanual "USB 10/100 LAN" 172.16.42.10 255.255.255.0

Либо разово после каждой перезагрузки:

    sudo ifconfig en10 inet 172.16.42.10 netmask 255.255.255.0 alias
