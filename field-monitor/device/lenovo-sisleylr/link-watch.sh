#!/bin/sh
# Состояние связи с камерой, раз в пять секунд, в /var/log/link-watch.log.
#
# Зачем отдельно от приложения. Приложение видит только то, что до него дошло:
# кадры, паузы, потери. Причина просадки частоты может лежать НИЖЕ — в качестве
# радиоканала, в скорости, выбранной драйвером, в повторах на уровне 802.11.
# Тащить всё это в приложение значило бы поселить в нём разбор вывода `iw`
# ради вопроса, который закроется за один вечер.
#
# Журналы сшиваются по времени суток: приложение печатает его в строке «поток:».
#
# Запуск:
#     /root/link-watch.sh &
# Остановка:
#     pkill -f link-watch

LOG=/var/log/link-watch.log

while :; do
    now=$(date '+%H:%M:%S')

    # Сигнал, скорость, повторы. Без iw остаётся /proc/net/wireless — там есть
    # уровень и число сбоев, этого хватает, чтобы отличить слабый сигнал.
    if command -v iw >/dev/null 2>&1; then
        link=$(iw dev wlan0 link 2>/dev/null | tr '\n' ' ')
        signal=$(echo "$link" | sed -n 's/.*signal: \(-\?[0-9]*\) dBm.*/\1/p')
        rate=$(echo "$link" | sed -n 's/.*tx bitrate: \([0-9.]*\) MBit.*/\1/p')
        rx=$(iw dev wlan0 station dump 2>/dev/null | sed -n 's/.*rx bitrate:[ \t]*\([0-9.]*\) MBit.*/\1/p')
        retries=$(iw dev wlan0 station dump 2>/dev/null | sed -n 's/.*tx retries:[ \t]*\([0-9]*\).*/\1/p')
        failed=$(iw dev wlan0 station dump 2>/dev/null | sed -n 's/.*tx failed:[ \t]*\([0-9]*\).*/\1/p')
    else
        signal=$(sed -n '3s/.*: *[0-9]* *-\?\([0-9]*\)\..*/-\1/p' /proc/net/wireless)
        rate=""; rx=""; retries=""; failed=""
    fi

    # Счётчики интерфейса: расхождение с числом собранных кадров показало бы,
    # что теряется между ядром и приложением, а не в эфире.
    rxb=$(cat /sys/class/net/wlan0/statistics/rx_bytes 2>/dev/null)
    rxp=$(cat /sys/class/net/wlan0/statistics/rx_packets 2>/dev/null)
    rxd=$(cat /sys/class/net/wlan0/statistics/rx_dropped 2>/dev/null)
    rxe=$(cat /sys/class/net/wlan0/statistics/rx_errors 2>/dev/null)

    # Нагрузка и частота: если бы тормозил прибор, а не камера, это было бы видно
    # здесь, а не в эфирных счётчиках.
    load=$(cut -d' ' -f1 /proc/loadavg)
    khz=$(cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq 2>/dev/null)
    # zone0 на этом аппарате — батарея, и значения не отдаёт вовсе; зоны
    # процессора идут дальше и называются cpuN-M-thermal. Поэтому зона ищется
    # по типу, а не по номеру.
    temp=""
    for z in /sys/class/thermal/thermal_zone*/; do
        case "$(cat "$z/type" 2>/dev/null)" in
            cpu*) t=$(cat "$z/temp" 2>/dev/null)
                  [ -n "$t" ] && temp="${temp:+$temp/}$((t / 1000))"
                  ;;
        esac
    done

    echo "$now сигнал ${signal:--} дБм, отдача ${rate:--} приём ${rx:--} Мбит, повторов ${retries:--}, сбоев ${failed:--} | rx ${rxb:--} байт ${rxp:--} пакетов, отброшено ${rxd:--}, ошибок ${rxe:--} | загрузка ${load:--}, ${khz:--} кГц, ${temp:--} °C" >> "$LOG"

    sleep 5
done
