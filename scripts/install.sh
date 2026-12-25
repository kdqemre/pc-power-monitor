#!/usr/bin/env bash
# Kullanıcı kurulumu: sudo gerektirmez. C++ ikililerini ~/.local altına kurar,
# systemd kullanıcı servisini etkinleştirir ve başlatır.
set -euo pipefail

PROJECT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
APP_DIR="$HOME/.local/share/pc-power-monitor"
BIN_DIR="$HOME/.local/bin"
UNIT_DIR="$HOME/.config/systemd/user"
APPS_DIR="$HOME/.local/share/applications"

if [ "$(id -u)" -eq 0 ]; then
    echo "Bu kurulum kullanıcı hesabıyla (sudo'suz) çalıştırılmalıdır." >&2
    exit 1
fi

if [ ! -x "$PROJECT_DIR/build/pc-power" ] || [ ! -x "$PROJECT_DIR/build/pc-power-rapl-helper" ]; then
    echo "==> C++ ikilileri derleniyor"
    "$PROJECT_DIR/scripts/build.sh"
fi

echo "==> Uygulama dosyaları: $APP_DIR"
install -d "$APP_DIR" "$APP_DIR/scripts" "$APP_DIR/systemd" "$BIN_DIR" "$UNIT_DIR" "$APPS_DIR"
# Eski Python sürümünün kurulu paketi varsa kaldır (veri klasörü korunur).
rm -rf "$APP_DIR/pc_power"
install -m 0644 "$PROJECT_DIR/README.md" "$APP_DIR/README.md"
install -m 0644 "$PROJECT_DIR/README.tr.md" "$APP_DIR/README.tr.md"
install -m 0644 "$PROJECT_DIR/LICENSE" "$APP_DIR/LICENSE"
install -D -m 0644 "$PROJECT_DIR/docs/screenshots/dashboard.png" \
    "$APP_DIR/docs/screenshots/dashboard.png"
install -m 0755 "$PROJECT_DIR/build/pc-power" "$BIN_DIR/pc-power"
install -m 0755 "$PROJECT_DIR/build/pc-power-rapl-helper" "$APP_DIR/pc-power-rapl-helper"
install -m 0755 "$PROJECT_DIR/scripts/install-rapl-helper.sh" "$APP_DIR/scripts/install-rapl-helper.sh"
install -m 0644 "$PROJECT_DIR/systemd/pc-power-rapl.service" "$APP_DIR/systemd/pc-power-rapl.service"
install -m 0644 "$PROJECT_DIR/systemd/pc-power-monitor.service" \
    "$UNIT_DIR/pc-power-monitor.service"
sed "s|@BIN@|$BIN_DIR/pc-power|g" \
    "$PROJECT_DIR/desktop/pc-power-monitor.desktop.in" \
    > "$APPS_DIR/pc-power-monitor.desktop"
chmod 0644 "$APPS_DIR/pc-power-monitor.desktop"
if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database "$APPS_DIR" >/dev/null 2>&1 || true
fi

echo "==> systemd kullanıcı servisi etkinleştiriliyor"
systemctl --user daemon-reload
systemctl --user enable pc-power-monitor.service >/dev/null
systemctl --user restart pc-power-monitor.service
sleep 1.5

if systemctl --user is-active --quiet pc-power-monitor.service; then
    echo "==> Servis çalışıyor: pc-power-monitor.service (C++)"
else
    echo "HATA: servis başlamadı. Günlük:" >&2
    systemctl --user --no-pager --lines=20 status pc-power-monitor.service >&2 || true
    journalctl --user -u pc-power-monitor.service -n 30 --no-pager >&2 || true
    exit 1
fi

if ! printf '%s' "$PATH" | tr ':' '\n' | grep -qx "$BIN_DIR"; then
    echo "Not: $BIN_DIR PATH'inizde değil. Şunu ekleyin: export PATH=\"$BIN_DIR:\$PATH\""
fi

cat <<EOF

Kullanım:
  pc-power status     anlık özeti terminale yazdırır
  pc-power dashboard  istatistik panelini açar
  pc-power stop       arka plan servisini durdurur
  pc-power start      arka plan servisini başlatır

Üst çubuktaki şimşek simgesine tıklayarak menüyü açabilirsiniz.

Kök RAPL yardımcısını C++ sürümüne geçirmek için (sudo şifresi ister):
  sudo "$APP_DIR/scripts/install-rapl-helper.sh"
EOF
