#!/usr/bin/env bash
# Tek seferlik root kurulumu: C++ RAPL okuyucusunu /usr/local'e ve systemd
# sistem servisine kurar. CPU paket gücünün "ölçüm" olarak görünmesini sağlar.
set -euo pipefail

if [ "$(id -u)" -ne 0 ]; then
    echo "Bu betik root yetkisi ister. Şöyle çalıştırın: sudo \"$0\"" >&2
    exit 1
fi

PROJECT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BIN=""
for candidate in "$PROJECT_DIR/pc-power-rapl-helper" "$PROJECT_DIR/build/pc-power-rapl-helper"; do
    if [ -x "$candidate" ]; then
        BIN="$candidate"
        break
    fi
done
if [ -z "$BIN" ]; then
    echo "C++ yardımcı ikilisi bulunamadı. Önce proje klasöründe ./scripts/build.sh çalıştırın." >&2
    exit 1
fi
if [ ! -f "$PROJECT_DIR/systemd/pc-power-rapl.service" ]; then
    echo "systemd/pc-power-rapl.service bulunamadı: $PROJECT_DIR" >&2
    exit 1
fi

LIB_DIR="/usr/local/lib/pc-power-monitor"
UNIT_PATH="/etc/systemd/system/pc-power-rapl.service"

echo "==> C++ RAPL yardımcısı kuruluyor: $LIB_DIR/pc-power-rapl-helper"
install -d -m 0755 "$LIB_DIR"
install -m 0755 "$BIN" "$LIB_DIR/pc-power-rapl-helper"
# Eski Python yardımcısı bizim önceki kurulumdan kalmışsa kaldır.
rm -f "$LIB_DIR/rapl_helper.py"
install -m 0644 "$PROJECT_DIR/systemd/pc-power-rapl.service" "$UNIT_PATH"

systemctl daemon-reload
systemctl enable pc-power-rapl.service >/dev/null
systemctl restart pc-power-rapl.service
sleep 1.5

echo
echo "==> Servis durumu"
systemctl --no-pager --lines=3 status pc-power-rapl.service || true
echo
echo "==> /run/pc-power-monitor/rapl.json"
if [ -r /run/pc-power-monitor/rapl.json ]; then
    cat /run/pc-power-monitor/rapl.json
else
    echo "Henüz yazılmadı. Günlük için: journalctl -u pc-power-rapl.service -n 20 --no-pager"
fi
echo
echo "Kullanıcı servisi birkaç saniye içinde CPU kaynağını 'ölçüm' (Intel RAPL) olarak günceller."
echo "Kontrol: pc-power status"
