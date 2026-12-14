#!/usr/bin/env bash
set -euo pipefail

DEFAULT_VERSION="$(tr -d '[:space:]' < /src/VERSION 2>/dev/null || echo 0.1.0)"
VERSION="${1:-${DEFAULT_VERSION}}"
PKG_NAME="print-kit"
ARCH="$(dpkg --print-architecture)"
OUT_DIR="/out"
BUILD_DIR="/tmp/build-release"
STAGE_DIR="/tmp/pkg-stage"
SHLIB_DIR="/tmp/shlib-work"
TAR_STAGE="/tmp/tar-stage/${PKG_NAME}"

echo "==> Building ${PKG_NAME} ${VERSION} (${ARCH}) on $(grep PRETTY_NAME /etc/os-release | cut -d= -f2)"

rm -rf "${BUILD_DIR}" "${STAGE_DIR}" "${SHLIB_DIR}" "${TAR_STAGE}"
mkdir -p "${BUILD_DIR}" "${OUT_DIR}" "${TAR_STAGE}"

CMAKE_ARGS=(-DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr -DPRINT_KIT_VERSION_OVERRIDE="${VERSION}")
if [ -f "/src/.wpsrpc-sdk/include/wps/wpsapi.h" ]; then
  echo "==> WPS RPC SDK found, enabling print-kit-wps helper"
  CMAKE_ARGS+=(-DWPS_SDK_ROOT=/src/.wpsrpc-sdk)
else
  echo "Missing WPS RPC SDK headers" >&2
  exit 1
fi

cd "${BUILD_DIR}"
cmake "${CMAKE_ARGS[@]}" /src
cmake --build "${BUILD_DIR}" -- -j"$(nproc)"

strip --strip-unneeded "${BUILD_DIR}/print-kit"
test -x "${BUILD_DIR}/print-kit-wps"
SHLIB_TARGETS=("${BUILD_DIR}/print-kit")
if [ -f "${BUILD_DIR}/print-kit-wps" ]; then
  strip --strip-unneeded "${BUILD_DIR}/print-kit-wps"
  SHLIB_TARGETS+=("${BUILD_DIR}/print-kit-wps")
fi

# Compute accurate Debian 10 / UOS 20 shared library dependencies
mkdir -p "${SHLIB_DIR}/debian"
cat > "${SHLIB_DIR}/debian/control" <<EOF
Source: ${PKG_NAME}
Section: utils
Priority: optional
Maintainer: sasaju <1289142675@qq.com>

Package: ${PKG_NAME}
Architecture: ${ARCH}
Description: Print Kit desktop batch printing utility
EOF

cd "${SHLIB_DIR}"
DEPS="$(dpkg-shlibdeps -O "${SHLIB_TARGETS[@]}" | sed -n 's/^shlibs:Depends=//p')"
test -n "${DEPS}"
echo "==> Detected Depends: ${DEPS}"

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

install -m 0644 /src/packaging/print-kit.desktop "${STAGE_DIR}/usr/share/applications/${PKG_NAME}.desktop"
sed -i 's/\r$//' "${STAGE_DIR}/usr/share/applications/${PKG_NAME}.desktop"
install -m 0644 /src/packaging/copyright "${STAGE_DIR}/usr/share/doc/${PKG_NAME}/copyright"
sed -i 's/\r$//' "${STAGE_DIR}/usr/share/doc/${PKG_NAME}/copyright"
install -m 0644 /src/LICENSE "${STAGE_DIR}/usr/share/doc/${PKG_NAME}/LICENSE"
sed -i 's/\r$//' "${STAGE_DIR}/usr/share/doc/${PKG_NAME}/LICENSE"
install -m 0644 /src/packaging/print-kit-uos-menu.desktop "${STAGE_DIR}/usr/share/deepin/dde-file-manager/oem-menuextensions/${PKG_NAME}.desktop"
sed -i 's/\r$//' "${STAGE_DIR}/usr/share/deepin/dde-file-manager/oem-menuextensions/${PKG_NAME}.desktop"
for f in /src/packaging/file-manager-actions/*.desktop; do
  bn="$(basename "${f}")"
  install -m 0644 "${f}" "${STAGE_DIR}/usr/share/file-manager/actions/${bn}"
  sed -i 's/\r$//' "${STAGE_DIR}/usr/share/file-manager/actions/${bn}"
done
install -m 0644 /src/packaging/print-kit.svg "${STAGE_DIR}/usr/share/icons/hicolor/scalable/apps/${PKG_NAME}.svg"

for size in 48 128 256; do
  rsvg-convert -w "${size}" -h "${size}" /src/packaging/print-kit.svg \
    -o "${STAGE_DIR}/usr/share/icons/hicolor/${size}x${size}/apps/${PKG_NAME}.png"
  chmod 0644 "${STAGE_DIR}/usr/share/icons/hicolor/${size}x${size}/apps/${PKG_NAME}.png"
done

INSTALLED_SIZE="$(du -sk "${STAGE_DIR}/usr" | awk '{print $1}')"

cat > "${STAGE_DIR}/DEBIAN/control" <<EOF
Package: ${PKG_NAME}
Version: ${VERSION}
Section: utils
Priority: optional
Architecture: ${ARCH}
Installed-Size: ${INSTALLED_SIZE}
Conflicts: cn.lifly.printkit
Depends: ${DEPS}, poppler-utils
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

DEB_FILE="${OUT_DIR}/${PKG_NAME}_${VERSION}_${ARCH}.deb"
dpkg-deb --root-owner-group -Zxz --build "${STAGE_DIR}" "${DEB_FILE}"

TAR_FILE="${OUT_DIR}/${PKG_NAME}-linux-${ARCH}.tar.gz"
tar -C /tmp/tar-stage -czf "${TAR_FILE}" "${PKG_NAME}"

echo "==> Built: ${DEB_FILE}"
dpkg-deb --info "${DEB_FILE}"
dpkg-deb --contents "${DEB_FILE}"
echo "==> Built: ${TAR_FILE}"
tar -tzvf "${TAR_FILE}"

# Also produce the UnionTech UOS App Store compliant DEB reusing the same binaries
if [ -f "/src/packaging/build-uos-deb.sh" ]; then
  sed -i 's/\r$//' /src/packaging/build-uos-deb.sh
  chmod +x /src/packaging/build-uos-deb.sh
  /src/packaging/build-uos-deb.sh "${VERSION}" "${BUILD_DIR}" "${DEPS}"
fi
