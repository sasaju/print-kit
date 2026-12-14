#!/usr/bin/env bash
# Build UnionTech UOS App Store compliant DEB package under /opt/apps/cn.lifly.printkit/
# Strictly follows UOS packaging rules:
#   - Lowercase reverse-domain AppID: cn.lifly.printkit
#   - All files under /opt/apps/cn.lifly.printkit/ (entries/, files/, info)
#   - 4-part numeric version {MAJOR}.{MINOR}.{PATCH}.{BUILD} matching control and info
#   - No postinst/postrm/preinst/prerm hook scripts
set -euo pipefail

APPID="cn.lifly.printkit"
DEFAULT_VERSION="$(tr -d '[:space:]' < /src/VERSION 2>/dev/null || echo 0.1.0)"
RAW_VERSION="${1:-${DEFAULT_VERSION}}"
BUILD_DIR="${2:-/tmp/build-release}"
DEPS_OVERRIDE="${3:-}"
ARCH="$(dpkg --print-architecture)"
OUT_DIR="/out"
STAGE_DIR="/tmp/uos-pkg-stage"
SHLIB_DIR="/tmp/uos-shlib-work"

normalize_uos_version() {
  local v="$1"
  local a b c d
  IFS='.' read -r a b c d <<< "${v}"
  a="${a%%[^0-9]*}"; a="${a:-0}"
  b="${b%%[^0-9]*}"; b="${b:-1}"
  c="${c%%[^0-9]*}"; c="${c:-0}"
  d="${d%%[^0-9]*}"; d="${d:-0}"
  echo "${a}.${b}.${c}.${d}"
}

UOS_VERSION="$(normalize_uos_version "${RAW_VERSION}")"
echo "==> Packaging UOS App Store DEB: ${APPID} ${UOS_VERSION} (${ARCH})"

mkdir -p "${OUT_DIR}"

# Build binaries if not already pre-built by build-deb.sh
if [ ! -x "${BUILD_DIR}/print-kit" ]; then
  rm -rf "${BUILD_DIR}"
  mkdir -p "${BUILD_DIR}"
  CMAKE_ARGS=(-DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="/opt/apps/${APPID}/files" -DPRINT_KIT_VERSION_OVERRIDE="${RAW_VERSION}")
  if [ -f "/src/.wpsrpc-sdk/include/wps/wpsapi.h" ]; then
    echo "==> WPS RPC SDK found, enabling print-kit-wps helper"
    CMAKE_ARGS+=(-DWPS_SDK_ROOT=/src/.wpsrpc-sdk)
  fi
  cd "${BUILD_DIR}"
  cmake "${CMAKE_ARGS[@]}" /src
  cmake --build "${BUILD_DIR}" -- -j"$(nproc)"
  strip --strip-unneeded "${BUILD_DIR}/print-kit"
  if [ -f "${BUILD_DIR}/print-kit-wps" ]; then
    strip --strip-unneeded "${BUILD_DIR}/print-kit-wps"
  fi
fi

test -x "${BUILD_DIR}/print-kit-wps" || { echo "Missing print-kit-wps" >&2; exit 1; }

# Compute shared library dependencies if not supplied
DEPS="${DEPS_OVERRIDE}"
if [ -z "${DEPS}" ]; then
  rm -rf "${SHLIB_DIR}"
  mkdir -p "${SHLIB_DIR}/debian"
  cat > "${SHLIB_DIR}/debian/control" <<EOF
Source: ${APPID}
Section: utils
Priority: optional
Maintainer: sasaju <1289142675@qq.com>

Package: ${APPID}
Architecture: ${ARCH}
Description: Print Kit desktop batch printing utility
EOF
  SHLIB_TARGETS=("${BUILD_DIR}/print-kit")
  if [ -f "${BUILD_DIR}/print-kit-wps" ]; then
    SHLIB_TARGETS+=("${BUILD_DIR}/print-kit-wps")
  fi
  cd "${SHLIB_DIR}"
  DEPS="$(dpkg-shlibdeps -O "${SHLIB_TARGETS[@]}" | sed -n 's/^shlibs:Depends=//p')"
  test -n "${DEPS}"
fi
echo "==> UOS Store Depends: ${DEPS}, poppler-utils"

rm -rf "${STAGE_DIR}"
APP_ROOT="${STAGE_DIR}/opt/apps/${APPID}"
mkdir -p \
  "${STAGE_DIR}/DEBIAN" \
  "${APP_ROOT}/files/bin" \
  "${APP_ROOT}/files/doc" \
  "${APP_ROOT}/entries/applications" \
  "${APP_ROOT}/entries/doc/${APPID}" \
  "${APP_ROOT}/entries/icons/hicolor/scalable/apps" \
  "${APP_ROOT}/entries/icons/hicolor/16x16/apps" \
  "${APP_ROOT}/entries/icons/hicolor/24x24/apps" \
  "${APP_ROOT}/entries/icons/hicolor/32x32/apps" \
  "${APP_ROOT}/entries/icons/hicolor/48x48/apps" \
  "${APP_ROOT}/entries/icons/hicolor/128x128/apps" \
  "${APP_ROOT}/entries/icons/hicolor/256x256/apps" \
  "${APP_ROOT}/entries/icons/hicolor/512x512/apps"

# Binaries
install -m 0755 "${BUILD_DIR}/print-kit" "${APP_ROOT}/files/bin/print-kit"
if [ -f "${BUILD_DIR}/print-kit-wps" ]; then
  install -m 0755 "${BUILD_DIR}/print-kit-wps" "${APP_ROOT}/files/bin/print-kit-wps"
fi

# Copyright & MIT license
install -m 0644 /src/packaging/copyright "${APP_ROOT}/files/doc/copyright"
sed -i 's/\r$//' "${APP_ROOT}/files/doc/copyright"
install -m 0644 /src/LICENSE "${APP_ROOT}/files/doc/LICENSE"
sed -i 's/\r$//' "${APP_ROOT}/files/doc/LICENSE"
install -m 0644 "${APP_ROOT}/files/doc/copyright" "${APP_ROOT}/entries/doc/${APPID}/copyright"
install -m 0644 "${APP_ROOT}/files/doc/LICENSE" "${APP_ROOT}/entries/doc/${APPID}/LICENSE"

# Single standard desktop entry under entries/applications/
install -m 0644 /src/packaging/cn.lifly.printkit.desktop "${APP_ROOT}/entries/applications/${APPID}.desktop"
sed -i 's/\r$//' "${APP_ROOT}/entries/applications/${APPID}.desktop"

# Test whether the UOS installer maps the DDE 5.x OEM menu from entries.
# Reuse the generic menu, but point both actions at the store binary.
MENU_DIR="${APP_ROOT}/entries/deepin/dde-file-manager/oem-menuextensions"
mkdir -p "${MENU_DIR}"
sed -e 's/\r$//' -e "s|^Icon=print-kit$|Icon=${APPID}|" \
    -e "s|^Exec=/usr/bin/print-kit |Exec=/opt/apps/${APPID}/files/bin/print-kit |" \
    /src/packaging/print-kit-uos-menu.desktop > "${MENU_DIR}/${APPID}.desktop"
chmod 0644 "${MENU_DIR}/${APPID}.desktop"

# SVG + standard PNG icon sizes under entries/icons/hicolor/
install -m 0644 /src/packaging/print-kit.svg "${APP_ROOT}/entries/icons/hicolor/scalable/apps/${APPID}.svg"
for size in 16 24 32 48 128 256 512; do
  rsvg-convert -w "${size}" -h "${size}" /src/packaging/print-kit.svg \
    -o "${APP_ROOT}/entries/icons/hicolor/${size}x${size}/apps/${APPID}.png"
  chmod 0644 "${APP_ROOT}/entries/icons/hicolor/${size}x${size}/apps/${APPID}.png"
done

# UOS Store mandatory info JSON
cat > "${APP_ROOT}/info" <<EOF
{
  "appid": "${APPID}",
  "name": "打印清单",
  "version": "${UOS_VERSION}",
  "arch": ["${ARCH}"],
  "permissions": {
    "autostart": false,
    "notification": true,
    "trayicon": true,
    "clipboard": false,
    "account": false,
    "bluetooth": false,
    "camera": false,
    "audio_record": false,
    "installed_apps": false
  }
}
EOF
chmod 0644 "${APP_ROOT}/info"

# Compute Installed-Size and md5sums (no postinst/postrm hooks allowed for UOS Store)
INSTALLED_SIZE="$(du -sk "${STAGE_DIR}/opt" | awk '{print $1}')"

cat > "${STAGE_DIR}/DEBIAN/control" <<EOF
Package: ${APPID}
Version: ${UOS_VERSION}
Section: utils
Priority: optional
Architecture: ${ARCH}
Installed-Size: ${INSTALLED_SIZE}
Conflicts: print-kit
Depends: ${DEPS}, poppler-utils
Maintainer: sasaju <1289142675@qq.com>
Homepage: https://github.com/sasaju/print-kit
Description: 打印清单 - 批量文档打印与 PDF 合并工具
 适用于统信 UOS 国产系统的批量打印与 PDF 合并工具，支持 Word、Excel、
 PPT、WPS 与 PDF 拖入队列，按整套或按文件顺序批量打印、打开方式快速打印、
 合并另存为 PDF 及打印记录管理。
EOF

(
  cd "${STAGE_DIR}"
  find opt -type f -print0 | sort -z | xargs -0 md5sum > "${STAGE_DIR}/DEBIAN/md5sums"
)
chmod 0644 "${STAGE_DIR}/DEBIAN/md5sums"

DEB_FILE="${OUT_DIR}/${APPID}_${UOS_VERSION}_${ARCH}.deb"
dpkg-deb --root-owner-group -Zxz --build "${STAGE_DIR}" "${DEB_FILE}"

echo "==> Built UOS Store DEB: ${DEB_FILE}"
dpkg-deb --info "${DEB_FILE}"
dpkg-deb --contents "${DEB_FILE}"
