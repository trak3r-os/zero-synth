#!/usr/bin/env bash
# ZERO-OS — install the zero-os systemd service and binaries.
# Idempotent and reversible (see scripts/uninstall.sh).
# Must be run with sudo on the device:
#   sudo scripts/install.sh
set -euo pipefail

if [[ $EUID -ne 0 ]]; then
  echo "Run with sudo: sudo $0" >&2
  exit 1
fi

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${BUILD_DIR:-$ROOT/build}"
PREFIX="${PREFIX:-/opt/zero-os}"

if [[ ! -x "$BUILD_DIR/tools/zero-os-daemon" ]]; then
  echo "Building first (no sudo needed for the build itself)..."
  sudo -u "${SUDO_USER:-$USER}" cmake -S "$ROOT" -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE=Release
  sudo -u "${SUDO_USER:-$USER}" cmake --build "$BUILD_DIR" -j "$(nproc)"
fi

if ! getent passwd zero-os >/dev/null; then
  useradd --system --gid audio --home-dir /var/lib/zero-os \
    --no-create-home --shell /usr/sbin/nologin zero-os
fi

install -d "$PREFIX/bin"
for binary in zero-os-daemon zero-render-demo zero-render-preset zero-usb-diag zero-panel-sim zero-mix-wav; do
  install -m 0755 "$BUILD_DIR/tools/$binary" "$PREFIX/bin/"
done
# Factory presets ship with the install.
install -d "$PREFIX/share/zero-os/presets"
while IFS= read -r -d '' preset; do
  relative_path="${preset#"$ROOT/presets/"}"
  install -D -m 0644 "$preset" "$PREFIX/share/zero-os/presets/$relative_path"
done < <(find "$ROOT/presets" -type f -name '*.json' -print0)
install -m 0644 "$ROOT"/{LICENSE,THIRD_PARTY.md} "$PREFIX/share/zero-os/"
for license in "$ROOT"/third_party/*/LICENSE; do
  component="$(basename "$(dirname "$license")")"
  install -D -m 0644 "$license" "$PREFIX/share/zero-os/third_party/$component/LICENSE"
done
install -d "$PREFIX/libexec/zero-os"
install -m 0755 "$ROOT"/scripts/{diagnose,set-profile,setup-usb-gadget,setup-usb-host,setup-hardware,usb-mode}.sh "$PREFIX/libexec/zero-os/"
install -d /etc/zero-os
# Runtime config: keep an existing one (it holds the active profile).
if [[ ! -f /etc/zero-os/zero-os.conf ]]; then
  install -m 0644 "$ROOT"/config/zero-os.conf /etc/zero-os/zero-os.conf
else
  cp -a /etc/zero-os/zero-os.conf /etc/zero-os/zero-os.conf.bak.$(date +%s)
  install -m 0644 "$ROOT"/config/zero-os.conf /etc/zero-os/zero-os.conf.new
  echo "Existing /etc/zero-os/zero-os.conf kept (backup alongside); new default at /etc/zero-os/zero-os.conf.new"
fi

# Back up any existing unit before replacing it.
if [[ -f /etc/systemd/system/zero-os.service ]] &&
   ! cmp -s "$ROOT/systemd/zero-os.service" /etc/systemd/system/zero-os.service; then
  cp -a /etc/systemd/system/zero-os.service /etc/systemd/system/zero-os.service.bak.$(date +%s)
fi
install -m 0644 "$ROOT/systemd/zero-os.service" /etc/systemd/system/zero-os.service
# USB mode switching (panel Settings > USB MODE): a root-side .path/.service pair applies the choice.
for unit in zero-usb-mode.service zero-usb-mode.path; do
  if [[ -f /etc/systemd/system/$unit ]] && ! cmp -s "$ROOT/systemd/$unit" /etc/systemd/system/$unit; then
    cp -a /etc/systemd/system/$unit /etc/systemd/system/$unit.bak.$(date +%s)
  fi
  install -m 0644 "$ROOT/systemd/$unit" /etc/systemd/system/$unit
done

systemctl daemon-reload
systemctl enable zero-os.service
# Enabled, not started: the default mode (ethernet) is what the board already runs.
systemctl enable zero-usb-mode.path zero-usb-mode.service
echo "Installed to $PREFIX, service enabled. Start with: systemctl start zero-os.service"
echo "Revert with: sudo scripts/uninstall.sh"
