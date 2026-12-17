#!/bin/bash
# Сборка приложения монитора и перенос на аппарат.
#
# ЗАПУСКАТЬ НА MAC, из корня репозитория:
#     ./app/monitor/build-and-deploy.sh
#
# Почему оркестрирует именно Mac. Прежний вариант запускался на Pi и оттуда шёл
# на аппарат по `ssh root@172.16.42.1`. Это не могло работать по двум причинам:
# на аппарате нет sshd (у нас telnet), и USB-сеть аппарата подключена к Mac, а не
# к Pi — с Pi адрес 172.16.42.1 недостижим в принципе. Ошибка глушилась через
# `|| echo`, поэтому перенос молча не происходил.
#
# Настоящая цепочка: Pi собирает (нативный aarch64 + Alpine chroot для musl) →
# Mac забирает бинарник по scp → Mac раздаёт по HTTP → аппарат забирает wget.

set -euo pipefail

REPO="$(cd "$(dirname "$0")/../.." && pwd)"
SRC="$REPO/app/monitor"
OUT="$REPO/build/out"
PI=pi5
PI_SRC='~/build/monitor/src'
CHROOT='$HOME/build/alpine-dev'
HTTP_PORT=8000

mkdir -p "$OUT"

echo "== исходники на Pi =="
ssh "$PI" "mkdir -p $PI_SRC"
scp -q "$SRC"/*.cpp "$SRC"/*.h "$SRC"/CMakeLists.txt "$PI:$PI_SRC/"

echo "== сборка в Alpine chroot =="
ssh "$PI" bash -s <<'REMOTE'
set -euo pipefail
CHROOT="$HOME/build/alpine-dev"
for fs in proc sys dev; do
    mountpoint -q "$CHROOT/$fs" || sudo mount --bind "/$fs" "$CHROOT/$fs"
done
sudo mkdir -p "$CHROOT/work/monitor"
sudo cp "$HOME/build/monitor/src/"* "$CHROOT/work/monitor/"
sudo chroot "$CHROOT" /bin/sh -c '
    set -e
    apk add --no-cache cmake build-base qt6-qtbase-dev libjpeg-turbo-dev pkgconf >/dev/null
    cd /work/monitor && rm -rf build && mkdir build && cd build
    cmake -DCMAKE_BUILD_TYPE=Release .. >/dev/null
    make -j4
'
sudo cp "$CHROOT/work/monitor/build/yi-monitor" "$HOME/build/yi-monitor"
sudo chmod 644 "$HOME/build/yi-monitor"
REMOTE

echo "== забираем бинарник =="
scp -q "$PI:~/build/yi-monitor" "$OUT/yi-monitor"
file "$OUT/yi-monitor"

echo "== раздаём и забираем на аппарат =="
# Адрес Mac в USB-сети меняется при каждой перезагрузке аппарата, поэтому
# слушаем на всех интерфейсах, а аппарат берёт адрес из собственной аренды DHCP.
pkill -f "http.server $HTTP_PORT" 2>/dev/null || true
( cd "$OUT" && python3 -m http.server "$HTTP_PORT" --bind 0.0.0.0 >/dev/null 2>&1 ) &
HTTP_PID=$!
trap 'kill $HTTP_PID 2>/dev/null || true' EXIT
sleep 1

python3 - "$HTTP_PORT" <<'PY'
import re, sys, os
sys.path.insert(0, os.path.join(os.environ.get("REPO", "."), "build"))
sys.path.insert(0, "build")
from phone import run

port = sys.argv[1]
lease = run("cat /var/lib/misc/dnsmasq.leases 2>/dev/null", timeout=30)
hosts = re.findall(r"172\.16\.42\.\d+", lease)
host = hosts[0] if hosts else "172.16.42.10"
print("  адрес Mac по аренде DHCP:", host)

out = run(
    "cd /root && wget -q http://%s:%s/yi-monitor -O yi-monitor.new "
    "&& mv yi-monitor.new yi-monitor && chmod +x yi-monitor && ls -l yi-monitor"
    % (host, port), timeout=180)
print(re.sub(r"\x1b\[[0-9;]*[a-zA-Z]", "", out).strip())
PY

echo "== готово =="
echo
echo "Запуск на аппарате (через build/phone.py):"
echo "  ./build/phone.py 'QT_QPA_PLATFORM=eglfs /root/yi-monitor &'"
echo "Поток с Mac для проверки:"
echo "  ./app/monitor/dummy_camera.py 172.16.42.1"
