#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(pwd)"
DEFAULT_VERSION="$(tr -d '[:space:]' < "${ROOT_DIR}/VERSION" 2>/dev/null || echo 0.1.0)"
VERSION="${1:-${DEFAULT_VERSION}}"
PKG_NAME="print-kit"
OUT_DIR="${ROOT_DIR}/dist"
BUILD_DIR="/tmp/print-kit-build"
STAGE_DIR="/tmp/print-kit-stage"
TAR_STAGE="/tmp/print-kit-tar/${PKG_NAME}"
SDK_DIR="${ROOT_DIR}/.wpsrpc-sdk"
HOST_ARCH="$(dpkg --print-architecture)"

echo "==> Building ${PKG_NAME} ${VERSION} (target: arm64, host: ${HOST_ARCH})"

rm -rf "${BUILD_DIR}" "${STAGE_DIR}" "${TAR_STAGE}" "${OUT_DIR}"
mkdir -p "${BUILD_DIR}" "${OUT_DIR}" "${TAR_STAGE}"

# Fetch WPS RPC SDK headers if not already checked out
if [ ! -f "${SDK_DIR}/include/wps/wpsapi.h" ]; then
  echo "==> Cloning wpsrpc-sdk headers..."
  git clone --depth 1 https://github.com/timxx/wpsrpc-sdk.git "${SDK_DIR}" \
    || git clone --depth 1 https://gh-proxy.com/https://github.com/timxx/wpsrpc-sdk.git "${SDK_DIR}" \
    || echo "==> Warning: failed to clone wpsrpc-sdk, building without print-kit-wps"
fi

CMAKE_ARGS=(-DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr -DPRINT_KIT_VERSION_OVERRIDE="${VERSION}")
if [ -f "${SDK_DIR}/include/wps/wpsapi.h" ]; then
  CMAKE_ARGS+=(-DWPS_SDK_ROOT="${SDK_DIR}")
fi

export DEBIAN_FRONTEND=noninteractive

if [ "${HOST_ARCH}" = "arm64" ]; then
  echo "==> Native ARM64 build"
  apt-get update
  apt-get install -y --no-install-recommends \
    build-essential cmake dpkg-dev qtbase5-dev libcups2-dev librsvg2-bin
  STRIP_BIN="strip"
else
  echo "==> Cross-compiling ARM64 on ${HOST_ARCH}"
  dpkg --add-architecture arm64
  # Restrict existing Ubuntu sources to amd64/i386 and add arm64 ubuntu-ports mirror
  CODENAME="$(. /etc/os-release && echo "${VERSION_CODENAME:-focal}")"
  sed -i 's/^deb http/deb [arch=amd64,i386] http/' /etc/apt/sources.list || true
  cat > /etc/apt/sources.list.d/arm64-ports.list <<EOF
deb [arch=arm64] https://mirrors.aliyun.com/ubuntu-ports/ ${CODENAME} main restricted universe multiverse
deb [arch=arm64] https://mirrors.aliyun.com/ubuntu-ports/ ${CODENAME}-updates main restricted universe multiverse
deb [arch=arm64] https://mirrors.aliyun.com/ubuntu-ports/ ${CODENAME}-security main restricted universe multiverse
EOF
  apt-get update
  apt-get install -y --no-install-recommends \
    build-essential cmake dpkg-dev librsvg2-bin \
    g++-aarch64-linux-gnu binutils-aarch64-linux-gnu \
    qtbase5-dev-tools qtbase5-dev:arm64 libcups2-dev:arm64

  TOOLCHAIN_FILE="${BUILD_DIR}/toolchain-arm64.cmake"
  cat > "${TOOLCHAIN_FILE}" <<'EOF'
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)
set(CMAKE_LIBRARY_ARCHITECTURE aarch64-linux-gnu)
set(CMAKE_C_COMPILER aarch64-linux-gnu-gcc)
set(CMAKE_CXX_COMPILER aarch64-linux-gnu-g++)
set(CMAKE_FIND_ROOT_PATH /usr/aarch64-linux-gnu /usr/lib/aarch64-linux-gnu /usr/include/aarch64-linux-gnu)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE BOTH)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
EOF
  CMAKE_ARGS+=(
    -DCMAKE_TOOLCHAIN_FILE="${TOOLCHAIN_FILE}"
    -DQt5_DIR=/usr/lib/aarch64-linux-gnu/cmake/Qt5
    -DCUPS_INCLUDE_DIR=/usr/include
    -DCUPS_LIBRARIES=/usr/lib/aarch64-linux-gnu/libcups.so
  )
  STRIP_BIN="aarch64-linux-gnu-strip"
fi

cd "${BUILD_DIR}"
cmake "${CMAKE_ARGS[@]}" "${ROOT_DIR}"
cmake --build "${BUILD_DIR}" -- -j"$(nproc)"

"${STRIP_BIN}" --strip-unneeded "${BUILD_DIR}/print-kit"
if [ -f "${BUILD_DIR}/print-kit-wps" ]; then
  "${STRIP_BIN}" --strip-unneeded "${BUILD_DIR}/print-kit-wps"
fi

# Assemble Debian package tree
mkdir -p \
  "${STAGE_DIR}/DEBIAN" \
  "${STAGE_DIR}/usr/bin" \
  "${STAGE_DIR}/usr/share/applications" \
  "${STAGE_DIR}/usr/share/doc/${PKG_NAME}" \
  "${STAGE_DIR}/usr/share/deepin/dde-file-manager/oem-menuextensions" \
  "${STAGE_DIR}/usr/share/file-manager/actions" \
  "${STAGE_DIR}/usr/share/icons/hicolor/scalable/apps" \
  "${STAGE_DIR}/usr/share/icons/hicolor/48x48/apps" \
  "${STAGE_DIR}/usr/share/icons/hicolor/128x128/apps" \
  "${STAGE_DIR}/usr/share/icons/hicolor/256x256/apps"

install -m 0755 "${BUILD_DIR}/print-kit" "${STAGE_DIR}/usr/bin/print-kit"
install -m 0755 "${BUILD_DIR}/print-kit" "${TAR_STAGE}/print-kit"
if [ -f "${BUILD_DIR}/print-kit-wps" ]; then
  install -m 0755 "${BUILD_DIR}/print-kit-wps" "${STAGE_DIR}/usr/bin/print-kit-wps"
  install -m 0755 "${BUILD_DIR}/print-kit-wps" "${TAR_STAGE}/print-kit-wps"
fi

install -m 0644 "${ROOT_DIR}/packaging/print-kit.desktop" "${STAGE_DIR}/usr/share/applications/${PKG_NAME}.desktop"
sed -i 's/\r$//' "${STAGE_DIR}/usr/share/applications/${PKG_NAME}.desktop"
install -m 0644 "${ROOT_DIR}/packaging/copyright" "${STAGE_DIR}/usr/share/doc/${PKG_NAME}/copyright"
sed -i 's/\r$//' "${STAGE_DIR}/usr/share/doc/${PKG_NAME}/copyright"
install -m 0644 "${ROOT_DIR}/LICENSE" "${STAGE_DIR}/usr/share/doc/${PKG_NAME}/LICENSE"
sed -i 's/\r$//' "${STAGE_DIR}/usr/share/doc/${PKG_NAME}/LICENSE"
install -m 0644 "${ROOT_DIR}/packaging/print-kit-uos-menu.desktop" "${STAGE_DIR}/usr/share/deepin/dde-file-manager/oem-menuextensions/${PKG_NAME}.desktop"
sed -i 's/\r$//' "${STAGE_DIR}/usr/share/deepin/dde-file-manager/oem-menuextensions/${PKG_NAME}.desktop"
for f in "${ROOT_DIR}"/packaging/file-manager-actions/*.desktop; do
  bn="$(basename "${f}")"
  install -m 0644 "${f}" "${STAGE_DIR}/usr/share/file-manager/actions/${bn}"
  sed -i 's/\r$//' "${STAGE_DIR}/usr/share/file-manager/actions/${bn}"
done
install -m 0644 "${ROOT_DIR}/packaging/print-kit.svg" "${STAGE_DIR}/usr/share/icons/hicolor/scalable/apps/${PKG_NAME}.svg"

for size in 48 128 256; do
  rsvg-convert -w "${size}" -h "${size}" "${ROOT_DIR}/packaging/print-kit.svg" \
    -o "${STAGE_DIR}/usr/share/icons/hicolor/${size}x${size}/apps/${PKG_NAME}.png"
  chmod 0644 "${STAGE_DIR}/usr/share/icons/hicolor/${size}x${size}/apps/${PKG_NAME}.png"
done

INSTALLED_SIZE="$(du -sk "${STAGE_DIR}/usr" | awk '{print $1}')"

cat > "${STAGE_DIR}/DEBIAN/control" <<EOF
Package: ${PKG_NAME}
Version: ${VERSION}
Section: utils
Priority: optional
Architecture: arm64
Installed-Size: ${INSTALLED_SIZE}
Depends: libc6 (>= 2.28), libcups2 (>= 2.2), libqt5concurrent5 (>= 5.11.3), libqt5core5a (>= 5.11.3), libqt5gui5 (>= 5.11.3), libqt5network5 (>= 5.11.3), libqt5widgets5 (>= 5.11.3), libstdc++6 (>= 5.2), poppler-utils
Maintainer: sasaju <1289142675@qq.com>
Description: 打印清单 - 批量文档打印与 PDF 合并工具
 适用于 ARM、Linux 国产系统的批量打印与 PDF 合并工具，支持 Word、Excel、PPT、WPS 与 PDF。
EOF

cat > "${STAGE_DIR}/DEBIAN/postinst" <<'EOF'
#!/bin/sh
set -e
if command -v update-desktop-database >/dev/null 2>&1; then
  update-desktop-database -q /usr/share/applications || true
fi
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
  gtk-update-icon-cache -q -t -f /usr/share/icons/hicolor || true
fi
exit 0
EOF

cat > "${STAGE_DIR}/DEBIAN/postrm" <<'EOF'
#!/bin/sh
set -e
if command -v update-desktop-database >/dev/null 2>&1; then
  update-desktop-database -q /usr/share/applications || true
fi
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
  gtk-update-icon-cache -q -t -f /usr/share/icons/hicolor || true
fi
exit 0
EOF

chmod 0755 "${STAGE_DIR}/DEBIAN/postinst" "${STAGE_DIR}/DEBIAN/postrm"

DEB_FILE="${OUT_DIR}/${PKG_NAME}_${VERSION}_arm64.deb"
dpkg-deb --root-owner-group -Zxz --build "${STAGE_DIR}" "${DEB_FILE}"

TAR_FILE="${OUT_DIR}/${PKG_NAME}-linux-arm64.tar.gz"
tar -C "/tmp/print-kit-tar" -czf "${TAR_FILE}" "${PKG_NAME}"

echo "==> Built artifacts:"
ls -lh "${OUT_DIR}"
file "${BUILD_DIR}/print-kit"
if [ -f "${BUILD_DIR}/print-kit-wps" ]; then file "${BUILD_DIR}/print-kit-wps"; fi
