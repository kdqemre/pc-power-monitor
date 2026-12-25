#!/usr/bin/env bash
# C++ ikililerini CMake ile derler. Gereken geliştirme paketleri:
#   sudo apt install g++ cmake pkg-config libgtk-4-dev libadwaita-1-dev \
#        libglib2.0-dev libcairo2-dev libsqlite3-dev libjson-glib-dev
set -euo pipefail

PROJECT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="$PROJECT_DIR/build"

if ! pkg-config --exists gtk4 libadwaita-1 glib-2.0 gio-2.0 cairo sqlite3 json-glib-1.0; then
    cat >&2 <<'EOF'
Gerekli C++ geliştirme paketleri bulunamadı. Şunları kurun:
  sudo apt install g++ cmake pkg-config libgtk-4-dev libadwaita-1-dev \
       libglib2.0-dev libcairo2-dev libsqlite3-dev libjson-glib-dev
EOF
    exit 1
fi

cmake -S "$PROJECT_DIR" -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE=Release
cmake --build "$BUILD_DIR" -j"$(nproc)"
echo "C++ ikilileri hazır: $BUILD_DIR/pc-power ve $BUILD_DIR/pc-power-rapl-helper"
