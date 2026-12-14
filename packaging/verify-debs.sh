#!/usr/bin/env bash
# Validate both release artifacts without installing them.
set -euo pipefail
out="${1:-dist}"
version="${2:-$(tr -d '[:space:]' < VERSION)}"
arch="${3:-arm64}"
[[ "$version" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]]
tmp="$(mktemp -d /tmp/print-kit-check.XXXXXXXX)"
trap 'rm -rf "$tmp"' EXIT
for pkg in print-kit cn.lifly.printkit; do
  v="$version"
  other=cn.lifly.printkit
  prefix=usr
  if [[ "$pkg" == cn.lifly.printkit ]]; then
    v="$version.0"
    other=print-kit
    prefix="opt/apps/$pkg/files"
  fi
  deb="$out/${pkg}_${v}_${arch}.deb"
  root="$tmp/$pkg"
  [[ "$(dpkg-deb -f "$deb" Package)" == "$pkg" ]]
  [[ "$(dpkg-deb -f "$deb" Version)" == "$v" ]]
  [[ "$(dpkg-deb -f "$deb" Architecture)" == "$arch" ]]
  [[ "$(dpkg-deb -f "$deb" Conflicts)" == "$other" ]]
  [[ "$(dpkg-deb -f "$deb" Depends)" == *poppler-utils* ]]
  dpkg-deb -R "$deb" "$root"
  for binary in print-kit print-kit-wps; do
    exe="$root/$prefix/bin/$binary"
    test -x "$exe"
    if [[ "$arch" == arm64 ]]; then
      LC_ALL=C readelf -h "$exe" | grep -q 'Machine:.*AArch64'
    fi
  done
done

cd "$root"
md5sum -c DEBIAN/md5sums
app="opt/apps/$pkg"
entry="$app/entries/applications/$pkg.desktop"
desktop-file-validate "$entry"
grep -Fx "Exec=/$prefix/bin/print-kit --open %F" "$entry"
grep -Fx "Exec=/$prefix/bin/print-kit --quick-print %F" "$entry"
grep -Fx "Exec=/$prefix/bin/print-kit --add %F" "$entry"
grep -Fx "Icon=$pkg" "$entry"
python3 - "$app" "$pkg" "$v" "$arch" <<'PY'
import configparser, json, struct, sys
from pathlib import Path

app, pkg, version, arch = sys.argv[1:]
root = Path(app)
menu = root / "entries/applications/context-menus" / (pkg + ".conf")
if (root / "entries/deepin").exists():
    sys.exit("Unexpected entries/deepin directory in UOS Store package")
cfg = configparser.ConfigParser(interpolation=None)
with menu.open(encoding="utf-8") as stream:
    cfg.read_file(stream)
if cfg["Menu Entry"]["Actions"] != "PrintKit":
    sys.exit("Invalid UOS context-menu root entry")
parent = cfg["Menu Action PrintKit"]
if parent["Actions"] != "QuickPrint:AddToList" or parent["Icon"] != pkg:
    sys.exit("Invalid UOS submenu")
if not {"SingleFile", "MultiFiles"} <= set(parent["X-DFM-MenuTypes"].split(":")):
    sys.exit("Missing single or multi-file menu")
if parent["X-DFM-SupportSchemes"] != "file" or "application/pdf" not in parent["MimeType"].split(":"):
    sys.exit("Invalid UOS submenu filter")
for action, flag in (("QuickPrint", "--quick-print"), ("AddToList", "--add")):
    item = cfg["Menu Action " + action]
    if item["Exec"] != f"/{app}/files/bin/print-kit {flag} %F" or item["Icon"] != pkg:
        sys.exit("Invalid UOS menu action: " + action)
info = json.loads((root / "info").read_text(encoding="utf-8"))
if (info["appid"], info["version"], info["arch"]) != (pkg, version, [arch]):
    sys.exit("info does not match control")
for path in Path(".").rglob("*"):
    if path.is_symlink():
        sys.exit("Unexpected symlink: " + str(path))
    if path.is_file() and root not in path.parents and str(path) not in ("DEBIAN/control", "DEBIAN/md5sums"):
        sys.exit("Unexpected path: " + str(path))
for size in (16, 24, 32, 48, 128, 256, 512):
    png = root / "entries/icons/hicolor" / f"{size}x{size}" / "apps" / (pkg + ".png")
    data = png.read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n" or struct.unpack(">II", data[16:24]) != (size, size):
        sys.exit("Bad icon: " + str(png))
PY
