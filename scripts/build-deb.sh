#!/usr/bin/env bash
# C++ ikililerini kurulabilir bir Debian (.deb) paketine paketler.
# Gereksinim: build/pc-power ve build/pc-power-rapl-helper (scripts/build.sh),
# dpkg-deb. Root yetkisi gerekmez.
set -euo pipefail

PROJECT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="$PROJECT_DIR/build"
DIST_DIR="$PROJECT_DIR/dist"
PKG_DIR="$PROJECT_DIR/packaging"

VERSION="$(sed -nE 's/^project\(pc_power_monitor VERSION ([0-9]+\.[0-9]+\.[0-9]+).*/\1/p' \
    "$PROJECT_DIR/CMakeLists.txt" | head -n1)"
if [ -z "$VERSION" ]; then
    echo "HATA: CMakeLists.txt içinde proje sürümü bulunamadı." >&2
    exit 1
fi
DEB_REVISION="${DEB_REVISION:-4}"
DEB_VERSION="${VERSION}-${DEB_REVISION}"
ARCH="${DEB_ARCH:-$(dpkg --print-architecture)}"
OUT="$DIST_DIR/pc-power-monitor_${DEB_VERSION}_${ARCH}.deb"

for bin in "$BUILD_DIR/pc-power" "$BUILD_DIR/pc-power-rapl-helper"; do
    if [ ! -x "$bin" ]; then
        echo "HATA: ikili bulunamadı: $bin" >&2
        echo "Önce ./scripts/build.sh çalıştırın." >&2
        exit 1
    fi
done

for file in \
    "$PKG_DIR/systemd/pc-power-monitor.service" \
    "$PKG_DIR/systemd/pc-power-rapl.service" \
    "$PKG_DIR/autostart/pc-power-monitor.desktop" \
    "$PKG_DIR/debian/preinst" \
    "$PKG_DIR/debian/postinst" \
     "$PKG_DIR/debian/prerm" \
     "$PKG_DIR/debian/postrm" \
     "$PKG_DIR/debian/migrate-user-install.sh" \
     "$PROJECT_DIR/desktop/pc-power-monitor.desktop.in" \
     "$PROJECT_DIR/README.md" \
     "$PROJECT_DIR/README.tr.md" \
     "$PROJECT_DIR/LICENSE" \
     "$PROJECT_DIR/docs/screenshots/dashboard.png"; do
    if [ ! -f "$file" ]; then
        echo "HATA: paket kaynağı eksik: $file" >&2
        exit 1
    fi
done

 STAGE="$(mktemp -d)"
 trap 'rm -rf "$STAGE"' EXIT
 chmod 0755 "$STAGE"

install -d -m 0755 \
    "$STAGE/DEBIAN" \
    "$STAGE/usr/bin" \
    "$STAGE/usr/lib/pc-power-monitor" \
    "$STAGE/usr/lib/systemd/system" \
    "$STAGE/usr/lib/systemd/user" \
    "$STAGE/usr/share/applications" \
    "$STAGE/usr/share/doc/pc-power-monitor" \
    "$STAGE/etc/systemd/system/multi-user.target.wants" \
    "$STAGE/etc/systemd/user/graphical-session.target.wants" \
    "$STAGE/etc/xdg/autostart"

install -m 0755 "$BUILD_DIR/pc-power" "$STAGE/usr/bin/pc-power"
 install -m 0755 "$BUILD_DIR/pc-power-rapl-helper" \
     "$STAGE/usr/lib/pc-power-monitor/pc-power-rapl-helper"
 install -m 0755 "$PKG_DIR/debian/migrate-user-install.sh" \
     "$STAGE/usr/lib/pc-power-monitor/migrate-user-install.sh"
 install -m 0644 "$PKG_DIR/systemd/pc-power-rapl.service" \
    "$STAGE/usr/lib/systemd/system/pc-power-rapl.service"
install -m 0644 "$PKG_DIR/systemd/pc-power-monitor.service" \
    "$STAGE/usr/lib/systemd/user/pc-power-monitor.service"
install -m 0644 "$PKG_DIR/autostart/pc-power-monitor.desktop" \
    "$STAGE/etc/xdg/autostart/pc-power-monitor.desktop"

sed "s|@BIN@|/usr/bin/pc-power|g" \
    "$PROJECT_DIR/desktop/pc-power-monitor.desktop.in" \
    > "$STAGE/usr/share/applications/pc-power-monitor.desktop"
chmod 0644 "$STAGE/usr/share/applications/pc-power-monitor.desktop"

install -m 0644 "$PROJECT_DIR/README.md" "$PROJECT_DIR/README.tr.md" \
    "$PROJECT_DIR/LICENSE" \
    "$STAGE/usr/share/doc/pc-power-monitor/"
install -D -m 0644 "$PROJECT_DIR/docs/screenshots/dashboard.png" \
    "$STAGE/usr/share/doc/pc-power-monitor/docs/screenshots/dashboard.png"

# Otomatik başlatma: root RAPL servisi açılışta, kullanıcı servisi grafik oturumda.
ln -s /usr/lib/systemd/system/pc-power-rapl.service \
    "$STAGE/etc/systemd/system/multi-user.target.wants/pc-power-rapl.service"
ln -s /usr/lib/systemd/user/pc-power-monitor.service \
    "$STAGE/etc/systemd/user/graphical-session.target.wants/pc-power-monitor.service"

for script in preinst postinst prerm postrm; do
    install -m 0755 "$PKG_DIR/debian/$script" "$STAGE/DEBIAN/$script"
done

INSTALLED_SIZE="$(du -sk "$STAGE/usr" | cut -f1)"
cat > "$STAGE/DEBIAN/control" <<EOF
Package: pc-power-monitor
Version: ${DEB_VERSION}
Architecture: ${ARCH}
Maintainer: Emre Öztürk <45230395+kdqemre@users.noreply.github.com>
Homepage: https://github.com/kdqemre/pc-power-monitor
Installed-Size: ${INSTALLED_SIZE}
Depends: libgtk-4-1, libadwaita-1-0, libcairo2, libglib2.0-0t64 | libglib2.0-0, libjson-glib-1.0-0, libsqlite3-0, libstdc++6, libgcc-s1, libc6
Section: utils
Priority: optional
Description: PC güç tüketimi izleyici ve üst çubuk göstergesi
 Anlık işlemci, ekran kartı, RAM, NVMe ve anakart gücünü toplar;
 günlük, haftalık ve aylık enerji tüketimini SQLite veritabanında saklar.
 GNOME üst çubuğunda özel şimşek simgesi ve canlı watt etiketi gösterir.
 .
 Intel RAPL yardımcısı açılışta systemd sistem servisi olarak, tray/arka
 plan toplayıcısı ise her grafik oturumunda otomatik başlar.
EOF
 chmod 0644 "$STAGE/DEBIAN/control"

 printf '%s\n' /etc/xdg/autostart/pc-power-monitor.desktop > "$STAGE/DEBIAN/conffiles"
 chmod 0644 "$STAGE/DEBIAN/conffiles"

 # Paketlenen normal dosyaların md5 listesi.
(
    cd "$STAGE"
    find . -type f ! -path './DEBIAN/*' -printf '%P\0' \
        | sort -z \
        | xargs -0 md5sum > DEBIAN/md5sums
)
chmod 0644 "$STAGE/DEBIAN/md5sums"

mkdir -p "$DIST_DIR"
rm -f "$OUT"
dpkg-deb --build --root-owner-group "$STAGE" "$OUT" >/dev/null

echo "Paket üretildi: $OUT"
sha256sum "$OUT"
