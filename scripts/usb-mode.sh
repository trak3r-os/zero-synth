#!/usr/bin/env bash
# ZERO-OS — apply the USB gadget mode chosen on the panel (Settings > USB MODE).
#
#   usb-mode.sh apply [--dry-run]       # read usb_mode= from the panel settings file; switch if needed
#   usb-mode.sh ethernet [--dry-run]    # force USB Ethernet only            (g_ether)
#   usb-mode.sh audio    [--dry-run]    # force USB MIDI + UAC2 audio, NO Ethernet (scripts/setup-usb-gadget.sh)
#   usb-mode.sh status
#
# Modes (audioface profile, Pi Zero = USB device on the OTG port):
#   ethernet - USB Ethernet only. This is the board's boot default (`modules-load=dwc2,g_ether`)
#              and the safe fallback: SSH over USB keeps working.
#   audio    - the production gadget: USB MIDI + UAC2 stereo 44.1 kHz S16. There is NO Ethernet
#              in this mode, so a USB SSH session is lost; use the panel (or a serial/keyboard
#              console) to go back. To keep Ethernet and audio together use scripts/uac2-bench.sh.
#
# The panel (Settings > USB MODE) only writes `usb_mode=ethernet|audio` into its settings file
# ($ZERO_PANEL_CONF, default /var/lib/zero-os/panel.conf). The daemon and the UI run as the
# unprivileged `zero-os` user and cannot touch the gadget; `zero-usb-mode.path` notices the file
# change and starts `zero-usb-mode.service` (root, this script, `apply`). It also runs at boot.
#
# Safety (AGENTS.md: scripts that touch system configuration):
#   * Runtime only: writes nothing to /boot, /etc or any unit. A reboot returns to g_ether, then
#     the boot-time `apply` re-applies the saved mode.
#   * The settings file is the source of truth: a mode forced by hand (`usb-mode.sh audio`) lasts only
#     until the next `apply`, i.e. the next time the panel saves a setting, or a reboot.
#   * Idempotent: asking for the mode that is already active changes nothing and exits 0.
#   * The settings file is untrusted input (owned by the zero-os user): it is never sourced, only
#     one strictly matched line `usb_mode=ethernet|audio` is read; anything else means `ethernet`.
#   * If the switch fails half-way an error path removes the half-built gadget and reloads
#     g_ether (same MACs / usb0 IPv4 when they were known), so the board never ends up with no
#     USB link because of a failed switch.
#   * Never touches a controller used by something else (e.g. the uac2-bench gadget), and does
#     nothing when there is no device controller (profile=standalone: the Pi is the USB host).
#   * Serialised with flock; a successful change restarts zero-os.service so the daemon re-opens
#     (or drops) the UAC2 sound card.
#
# Test hooks (no root needed with --dry-run): ZERO_PANEL_CONF, ZERO_UDC_DIR, ZERO_GADGET_SCRIPT;
# ZERO_NO_DAEMON_RESTART=1 skips the zero-os.service restart (bench runs on a live daemon).
set -euo pipefail

PANEL_CONF="${ZERO_PANEL_CONF:-/var/lib/zero-os/panel.conf}"
UDC_DIR="${ZERO_UDC_DIR:-/sys/class/udc}"
CFG="${ZERO_CFG:-/sys/kernel/config/usb_gadget}"
STATE="${ZERO_USB_MODE_STATE:-/run/zero-usb-mode.state}"
LOCK="${ZERO_USB_MODE_LOCK:-/run/zero-usb-mode.lock}"
GADGET="zero_os"   # gadget name used by setup-usb-gadget.sh; also what sysfs reports as `function`
SELF="$(readlink -f "${BASH_SOURCE[0]}")"
GADGET_SCRIPT="${ZERO_GADGET_SCRIPT:-$(dirname "$SELF")/setup-usb-gadget.sh}"

CMD="${1:-}"
[[ $# -gt 0 ]] && shift
DRY=0
for a in "$@"; do
  case "$a" in
    --dry-run) DRY=1 ;;
    *) echo "unknown option: $a" >&2; exit 2 ;;
  esac
done

say() { printf '[usb-mode] %s\n' "$*"; }
need_root() {
  if (( ! DRY )) && [[ $EUID -ne 0 ]]; then
    echo "Run with sudo: sudo $0 $CMD" >&2
    exit 1
  fi
}

valid_mac() { # echo $1 if it is a colon-separated MAC, nothing otherwise
  if [[ "${1:-}" =~ ^([0-9A-Fa-f]{2}:){5}[0-9A-Fa-f]{2}$ ]]; then echo "$1"; fi
  return 0
}

# Requested mode from the panel settings file; anything unexpected -> ethernet (the safe mode).
desired_mode() {
  local v=""
  if [[ -r "$PANEL_CONF" && ! -L "$PANEL_CONF" ]]; then
    v="$(sed -n 's/^usb_mode=\(ethernet\|audio\)$/\1/p' "$PANEL_CONF" | tail -1)"
  fi
  echo "${v:-ethernet}"
}

# Echo the one device controller name, or nothing (with a message) when there is none.
udc_name() {
  local c=("$UDC_DIR"/*)
  if (( ${#c[@]} != 1 )) || [[ ! -e "${c[0]}" ]]; then return 1; fi
  echo "${c[0]##*/}"
}

# What is bound to the controller: ethernet | audio | none | other:<name>
current_mode() {
  local udc="$1" fn=""
  [[ -r "$UDC_DIR/$udc/function" ]] && fn="$(cat "$UDC_DIR/$udc/function")"
  case "$fn" in
    g_ether) echo ethernet ;;
    "$GADGET") echo audio ;;
    "") echo none ;;
    *) echo "other:$fn" ;;
  esac
}

run() { if (( DRY )); then printf '  DRY-RUN: %s\n' "$*"; else "$@"; fi; }

save_state() { # remember what the host-side USB Ethernet interface relies on
  local dev_addr="" host_addr="" ipv4=""
  [[ -r /sys/class/net/usb0/address ]] && dev_addr="$(valid_mac "$(cat /sys/class/net/usb0/address)")"
  host_addr="$(valid_mac "$(ip -o neigh show dev usb0 2>/dev/null | awk '{for(i=1;i<NF;i++) if($i=="lladdr"){print $(i+1); exit}}')")"
  ipv4="$(ip -4 -o addr show usb0 2>/dev/null | awk '{print $4}' | head -1 || true)"
  { echo "HOST_ADDR=$host_addr"; echo "DEV_ADDR=$dev_addr"; echo "USB0_IPV4=$ipv4"; } > "$STATE"
  say "saved usb0 state: host=$host_addr dev=$dev_addr ipv4=$ipv4"
}

remove_gadget() { # unbind and delete the zero_os gadget (best effort, safe to repeat)
  local g="$CFG/$GADGET" l
  [[ -d "$g" ]] || return 0
  echo "" > "$g/UDC" 2>/dev/null || true
  for l in "$g"/configs/c.1/*; do [[ -L "$l" ]] && rm -f "$l"; done
  rmdir "$g"/configs/c.1/strings/0x409 "$g"/configs/c.1 2>/dev/null || true
  rmdir "$g"/functions/* 2>/dev/null || true
  rmdir "$g"/strings/0x409 2>/dev/null || true
  rmdir "$g" 2>/dev/null || true
}

load_g_ether() { # g_ether again, with the saved MACs so the host interface keeps its name
  local host_addr="" dev_addr="" ipv4="" opts=()
  if [[ -f "$STATE" ]]; then
    host_addr="$(sed -n 's/^HOST_ADDR=//p' "$STATE" | head -1)"; host_addr="$(valid_mac "$host_addr")"
    dev_addr="$(sed -n 's/^DEV_ADDR=//p' "$STATE" | head -1)";   dev_addr="$(valid_mac "$dev_addr")"
    ipv4="$(sed -n 's/^USB0_IPV4=//p' "$STATE" | head -1)"
  fi
  if [[ -n "$host_addr" ]]; then opts+=("host_addr=$host_addr"); fi
  if [[ -n "$dev_addr"  ]]; then opts+=("dev_addr=$dev_addr"); fi
  modprobe g_ether "${opts[@]}"
  for _ in $(seq 1 20); do [[ -e /sys/class/net/usb0 ]] && break; sleep 0.5; done
  ip link set usb0 up 2>/dev/null || true
  if [[ -n "$ipv4" && "$ipv4" =~ ^[0-9.]+/[0-9]+$ ]]; then
    sleep 3 # let NetworkManager apply its own profile first
    ip -4 -o addr show usb0 | grep -q "${ipv4%/*}" || ip addr add "$ipv4" dev usb0 || true
  fi
}

restart_daemon() { # the daemon must re-open (or drop) the UAC2 sound card after a mode change
  if [[ -n "${ZERO_NO_DAEMON_RESTART:-}" ]]; then say "ZERO_NO_DAEMON_RESTART set: not restarting zero-os.service"; return 0; fi
  if command -v systemctl >/dev/null 2>&1; then
    # --no-block: this runs inside a oneshot unit that can be part of the boot transaction;
    # waiting for the restart job there could stall or deadlock.
    systemctl reset-failed zero-os.service 2>/dev/null || true
    systemctl try-restart --no-block zero-os.service 2>/dev/null || true
  fi
}

to_audio() {
  local udc="$1"
  say "ethernet -> audio (USB Ethernet goes away; MIDI + UAC2 appear)"
  if (( DRY )); then
    say "plan: save usb0 MACs/IPv4; modprobe -r g_ether; $GADGET_SCRIPT; restart zero-os.service"
    return 0
  fi
  save_state
  modprobe -r g_ether
  if ! "$GADGET_SCRIPT"; then
    say "audio gadget failed; ROLLBACK to g_ether"
    remove_gadget
    load_g_ether
    return 1
  fi
  if [[ "$(current_mode "$udc")" != "audio" ]]; then
    say "audio gadget did not bind; ROLLBACK to g_ether"
    remove_gadget
    load_g_ether
    return 1
  fi
  restart_daemon
  say "audio mode active"
}

to_ethernet() {
  local udc="$1"
  say "audio -> ethernet"
  if (( DRY )); then
    say "plan: remove the $GADGET gadget; modprobe g_ether (saved MACs when known); restart zero-os.service"
    return 0
  fi
  remove_gadget
  load_g_ether
  if [[ "$(current_mode "$udc")" != "ethernet" ]]; then
    say "g_ether did not come back"
    return 1
  fi
  rm -f "$STATE"
  restart_daemon
  say "ethernet mode active"
}

switch_to() {
  local want="$1" udc cur
  if ! udc="$(udc_name)"; then
    say "no USB device controller (profile=standalone, or dwc2 not in peripheral mode): nothing to do"
    return 0
  fi
  cur="$(current_mode "$udc")"
  if [[ "$cur" == "$want" ]]; then
    say "already in $want mode: nothing to do (idempotent)"
    return 0
  fi
  case "$cur" in
    ethernet|audio|none) ;;
    *) say "controller is used by '${cur#other:}': refusing to unbind it (is the uac2-bench gadget up?)"; return 1 ;;
  esac
  case "$want" in
    audio)    if [[ "$cur" == none ]]; then say "no gadget bound; creating audio gadget"; fi; to_audio "$udc" ;;
    ethernet) to_ethernet "$udc" ;;
  esac
}

case "$CMD" in
  status)
    if udc="$(udc_name)"; then
      say "controller: $udc  active: $(current_mode "$udc")  requested (panel): $(desired_mode)"
    else
      say "no USB device controller (profile=standalone?)  requested (panel): $(desired_mode)"
    fi
    ;;
  apply)
    need_root
    mkdir -p "$(dirname "$LOCK")" 2>/dev/null || true
    if (( ! DRY )); then exec 9>"$LOCK"; flock 9; fi
    switch_to "$(desired_mode)"
    ;;
  ethernet|audio)
    need_root
    if (( ! DRY )); then exec 9>"$LOCK"; flock 9; fi
    switch_to "$CMD"
    ;;
  *) sed -n '2,12p' "$0"; exit 2 ;;
esac
