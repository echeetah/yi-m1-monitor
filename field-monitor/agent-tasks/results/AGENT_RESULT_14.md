# Отчёт: Подключение к Wi-Fi камере YI M1

## 1. Проблема с MAC-адресом

На чипах Qualcomm с радио WCNSS (Pronto/Iris) MAC-адрес не зашит жестко в радиочасть, а считывается из файловой системы (обычно раздела `persist` или `efs`) специальным демоном (например, `wcnss_service` в Android) или передаётся загрузчиком через Device Tree, после чего записывается в sysfs драйвера перед инициализацией интерфейса.

Так как мы не можем точно гарантировать, где он лежит в вашей прошивке, вот список мест и команд для проверки:

**Места хранения (для проверки в дампах `persist` и `efs`):**
1. `/persist/wlan_mac.bin` (самый частый вариант для WCNSS).
2. Внутри `/persist/WCNSS_qcom_wlan_nv.bin` (бинарный файл с калибровками NV).
3. `/efs/wifi/.mac.info` (если прошивка использует структуру EFS).

**Команды для поиска в дампах на ПК:**
* Смонтировать образы для просмотра файлов (только чтение):
  ```sh
  mkdir -p /tmp/persist /tmp/efs1
  sudo mount -o ro,loop device/lenovo-sisleylr/backup/persist.img /tmp/persist
  sudo mount -o ro,loop device/lenovo-sisleylr/backup/efs1.img /tmp/efs1
  find /tmp/persist /tmp/efs1 -name "*mac*" -o -name "*wlan*"
  ```
* Если файл MAC найден, он может содержать текст `02:11:22:33:44:55` или просто 6 байт в HEX. Прочитать текстовый: `cat /tmp/persist/wlan_mac.bin`. Бинарный: `hexdump -C /tmp/persist/wlan_mac.bin`.

**Команды для поиска на самом аппарате (из работающей системы):**
* В Device Tree (загрузчик мог передать MAC туда):
  `hexdump -C /sys/firmware/devicetree/base/qcom,wlan-mac-address`
  `hexdump -C /sys/firmware/devicetree/base/local-mac-address`
* Если MAC так и не найден, на этапе тестов безопасно использовать любой сгенерированный локально-администрируемый MAC, например:
  `ip link set wlan0 address 02:11:22:33:44:55`

## 2. База регуляторных правил (regulatory.db)

**Что ограничивает:** Отсутствие базы переводит драйвер `cfg80211` в режим `World Regulatory Domain` (глобальный). В этом режиме драйвер применяет самые строгие ограничения: запрещает использование 5 ГГц частот (особенно DFS каналов) и каналов 12-13 в диапазоне 2.4 ГГц, а также снижает максимальную мощность передатчика (Tx power), что влияет на дальность.

**Где взять:** Так как интернета на аппарате нет, нужно скачать файлы `regulatory.db` и `regulatory.db.p7s` на ПК из официального репозитория ядра:
[https://git.kernel.org/pub/scm/linux/kernel/git/sforshee/wireless-regdb.git/tree/](https://git.kernel.org/pub/scm/linux/kernel/git/sforshee/wireless-regdb.git/tree/)

**Куда положить:** Загрузить файлы на устройство и положить в каталог `/lib/firmware/` (то есть `/lib/firmware/regulatory.db` и `/lib/firmware/regulatory.db.p7s`). При следующей загрузке ядра (или модуля радио) база подхватится автоматически.

## 3. Фактические возможности диапазона (2.4 / 5 ГГц)

Для проверки реальных возможностей драйвера и чипа, после того как интерфейс поднят (пусть и с тестовым MAC-адресом), выполните на аппарате команду из пакета `iw` (должен быть установлен, либо занести бинарник):
```sh
iw phy phy0 info
```
*(Или `iw list`, что то же самое)*

**В выводе нужно искать разделы `Band 1:` и `Band 2:`:**
* Если есть только `Band 1:`, то чип (wcn3620) поддерживает только 2.4 ГГц.
* Если присутствует `Band 2:`, то чип (wcn3660/wcn3680) поддерживает и 5 ГГц. Там же будут списки поддерживаемых каналов, частот и их разрешенная мощность (Tx dBm).

---

## 4. Как подключиться к точке WPA2 (Минимальный набор)

**Инструменты:** Потребуется `wpa_supplicant`. Так как интернета на аппарате нет, нужно вручную перенести `.apk` пакет `wpa_supplicant` (и его зависимости, например `libnl3`, `pcsc-lite-libs`) из репозиториев Alpine 3.21 для вашей архитектуры (aarch64/armv7) и установить через `apk add --allow-untrusted /path/to/*.apk`. Альтернатива — собрать статический бинарник. 
(Примечание: busybox иногда собирают с апплетом wpa_supplicant, но в стандартном Alpine он урезан и для полноценного WPA2 нужен внешний wpa_supplicant).

Для получения адреса конфликтов с `dnsmasq` на `usb0` не будет — `dnsmasq` слушает порты и раздает адреса как сервер, а клиенту Wi-Fi нужен DHCP-клиент (`udhcpc`).

**Конфигурация `/etc/wpa_supplicant.conf`:**
```ini
ctrl_interface=/var/run/wpa_supplicant
update_config=1

network={
    ssid="ИМЯ_СЕТИ_КАМЕРЫ"
    psk="ПАРОЛЬ_КАМЕРЫ"
    key_mgmt=WPA-PSK
    scan_ssid=1
}
```
*(Параметр `scan_ssid=1` полезен, если точка скрытая, но он не мешает и для обычных).*

## 5. Служба автоподключения (OpenRC)

Так как камера поднимает точку не сразу, `wpa_supplicant` работает как демон, который автоматически пересканирует эфир в фоновом режиме и подключится, как только камера появится. Служба должна просто запустить `wpa_supplicant` и DHCP-клиент `udhcpc` в фоне.

Создайте файл `/etc/init.d/wifi_camera` и сделайте его исполняемым (`chmod +x /etc/init.d/wifi_camera`):

```sh
#!/sbin/openrc-run

name="wifi_camera"
description="Auto-connect to YI M1 Camera AP"

depend() {
    need localmount
    after modules
}

start() {
    ebegin "Starting Wi-Fi connection"
    
    # 1. Задаём MAC (если не нашли настоящий)
    ip link set wlan0 address 02:11:22:33:44:55
    ip link set wlan0 up
    
    # 2. Запускаем wpa_supplicant в фоне (-B)
    wpa_supplicant -B -i wlan0 -c /etc/wpa_supplicant.conf -P /var/run/wpa_supplicant_wlan0.pid
    
    # 3. Запускаем dhcp-клиент в фоне (-b), он будет пробовать получить IP и ждать
    udhcpc -b -i wlan0 -x hostname:yi-monitor -p /var/run/udhcpc_wlan0.pid
    
    eend $?
}

stop() {
    ebegin "Stopping Wi-Fi connection"
    if [ -f /var/run/udhcpc_wlan0.pid ]; then
        kill $(cat /var/run/udhcpc_wlan0.pid)
    fi
    if [ -f /var/run/wpa_supplicant_wlan0.pid ]; then
        kill $(cat /var/run/wpa_supplicant_wlan0.pid)
    fi
    ip link set wlan0 down
    eend 0
}
```
Активация автозапуска: `rc-update add wifi_camera default`.

## 6. Порядок ручной проверки и оценка качества связи

Последовательность действий в консоли (через telnet на `usb0`):

1. **Подъём интерфейса с подменой MAC:**
   ```sh
   ip link set wlan0 address 02:11:22:33:44:55
   ip link set wlan0 up
   ```
2. **Проверка, что радио видит сети (камера должна быть включена):**
   ```sh
   iw dev wlan0 scan | grep SSID
   ```
   *Вы должны увидеть SSID камеры.*
3. **Подключение:**
   ```sh
   wpa_supplicant -B -i wlan0 -c /etc/wpa_supplicant.conf
   ```
4. **Проверка статуса подключения к точке:**
   ```sh
   iw dev wlan0 link
   ```
   *Должно вывести `Connected to [MAC-камеры]` и показать текущую скорость.*
5. **Получение IP-адреса:**
   ```sh
   udhcpc -i wlan0 -q
   ```
6. **Оценка качества связи:**
   * **Уровень сигнала и помехи:** `iw dev wlan0 link` покажет строку `signal: -50 dBm`. Чем ближе к 0, тем лучше (например, -40 отлично, -80 плохо). Там же будет указана текущая канальная скорость (rx bitrate / tx bitrate).
   * **Постоянный мониторинг сигнала (обновление каждую секунду):**
     ```sh
     watch -n 1 iw dev wlan0 link
     ```
   * **Оценка потерь пакетов и пинга (задержки):**
     ```sh
     ping -i 0.2 <IP_КАМЕРЫ>
     ```
     *(Пинг 5 раз в секунду `-i 0.2` покажет джиттер (колебания задержки) и дропы, критичные для видеопотока).*
