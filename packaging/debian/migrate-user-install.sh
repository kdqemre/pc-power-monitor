#!/bin/sh
# Eski elle kurulumun (~/install.sh) kullanıcı altındaki kalıntılarını temizler.
# Kullanım: migrate-user-install.sh [--no-systemd] KULLANICI HOME UID
# Veri klasörü (~/.local/share/pc-power-monitor/data) korunur.
set -eu

NO_SYSTEMD=0
if [ "${1:-}" = "--no-systemd" ]; then
    NO_SYSTEMD=1
    shift
fi

if [ "$#" -lt 3 ]; then
    echo "Kullanım: $0 [--no-systemd] KULLANICI HOME UID" >&2
    exit 2
fi

user_name=$1
user_home=$2
user_uid=$3

case "$user_name" in
    ''|*[!A-Za-z0-9._-]*) exit 0 ;;
esac
case "$user_uid" in
    ''|*[!0-9]*) exit 0 ;;
esac
[ -d "$user_home" ] || exit 0

unit="$user_home/.config/systemd/user/pc-power-monitor.service"
wants="$user_home/.config/systemd/user/graphical-session.target.wants/pc-power-monitor.service"
binary="$user_home/.local/bin/pc-power"
desktop="$user_home/.local/share/applications/pc-power-monitor.desktop"
appdir="$user_home/.local/share/pc-power-monitor"

# Yalnızca bu uygulamanın eski elle kurulumuna ait imzaları temizle.
legacy=0
if [ -f "$unit" ] \
    && grep -q 'ExecStart=.*pc-power daemon' "$unit" 2>/dev/null \
    && grep -q '\.local/bin/pc-power' "$unit" 2>/dev/null; then
    legacy=1
fi
if [ "$legacy" -eq 0 ] && [ -f "$binary" ] && [ -f "$appdir/pc-power-rapl-helper" ] \
    && [ -f "$appdir/README.md" ] \
    && grep -q 'PC Güç İzleme' "$appdir/README.md" 2>/dev/null; then
    legacy=1
fi
[ "$legacy" -eq 1 ] || exit 0

runtime_dir="/run/user/$user_uid"
bus_path="$runtime_dir/bus"
can_systemd=0
if [ "$NO_SYSTEMD" -eq 0 ] && [ "$(id -u)" -eq 0 ] && [ -S "$bus_path" ] \
    && command -v runuser >/dev/null 2>&1 && command -v systemctl >/dev/null 2>&1; then
    can_systemd=1
fi

as_user() {
    runuser -u "$user_name" -- env \
        XDG_RUNTIME_DIR="$runtime_dir" \
        DBUS_SESSION_BUS_ADDRESS="unix:path=$bus_path" \
        systemctl --user "$@"
}

was_active=0
if [ "$can_systemd" -eq 1 ]; then
    if as_user is-active --quiet pc-power-monitor.service >/dev/null 2>&1; then
        was_active=1
    fi
    as_user stop pc-power-monitor.service >/dev/null 2>&1 || true
fi

rm -f "$unit" "$wants" "$binary" "$desktop"
rm -f "$appdir/README.md" "$appdir/project.md" "$appdir/pc-power-rapl-helper"
rm -f "$appdir/scripts/install-rapl-helper.sh"
rm -f "$appdir/systemd/pc-power-rapl.service"
rmdir "$appdir/scripts" "$appdir/systemd" 2>/dev/null || true
rmdir "$appdir" 2>/dev/null || true

if [ "$can_systemd" -eq 1 ]; then
    as_user daemon-reload >/dev/null 2>&1 || true
    if [ "$was_active" -eq 1 ] || as_user is-active --quiet graphical-session.target >/dev/null 2>&1; then
        as_user start pc-power-monitor.service >/dev/null 2>&1 || true
    fi
fi

echo "pc-power-monitor: eski kullanıcı kurulumu temizlendi ($user_home); veri korundu."
exit 0
