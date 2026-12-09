#!/usr/bin/env bash
# ZERO-OS — bench switch: replace the legacy `g_ether` USB Ethernet gadget with a
# ConfigFS composite gadget that carries USB Ethernet (ECM) AND the synth's
# UAC2 stereo audio + USB MIDI, so the SSH link over USB stays up while the audio
# gadget is exercised from the host computer.
#
#   sudo scripts/uac2-bench.sh up [--revert-after MIN]   # default 30; 0 = never
#   sudo scripts/uac2-bench.sh down                      # back to g_ether
#   sudo scripts/uac2-bench.sh check                     # build the gadget WITHOUT binding it (link untouched)
#   scripts/uac2-bench.sh status
#   scripts/uac2-bench.sh up --dry-run                   # print the plan, change nothing
#
# Safety properties (AGENTS.md: scripts that touch system configuration):
#   * Runtime only: writes nothing to /boot, /etc or any unit. A reboot returns
#     the board to its normal g_ether state.
#   * Reversible: `down` restores g_ether with the SAME host/device MAC addresses
#     and the same usb0 IPv4 address (saved in /run/zero-uac2-bench.state), so the
#     host's existing USB-Ethernet interface and address keep working.
#   * Dead-man timer: unless --revert-after 0, a transient systemd timer runs
#     `down` after MIN minutes even if nobody is logged in.
#   * Idempotent: `up` on an already-active bench gadget is a no-op; `down` on a
#     board that is not switched is a no-op.
#   * `up` loads all modules and builds the whole gadget before it drops g_ether; if any
#     step fails an ERR trap removes the gadget and restores g_ether (same MACs/IPv4).
#     Output goes to the systemd journal (journalctl -u zero-uac2-bench-up) and $LOG.
#   * Never unbinds a controller that something else (not g_ether / this script)
#     is using.
# Not validated on macOS/Windows hosts; the ECM interface needs a Linux/macOS host.
set -euo pipefail

GADGET="zero_uac2_bench"
CFG=/sys/kernel/config/usb_gadget
STATE=/run/zero-uac2-bench.state
LOG=/run/zero-uac2-bench.log
SELF="$(readlink -f "${BASH_SOURCE[0]}")"
DRY=0
REVERT_MIN=30
CMD="${1:-}"
[[ $# -gt 0 ]] && shift

while [[ $# -gt 0 ]]; do
  case "$1" in
    --dry-run) DRY=1 ;;
    --revert-after) REVERT_MIN="${2:?--revert-after needs minutes}"; shift ;;
    *) echo "unknown option: $1" >&2; exit 2 ;;
  esac
  shift
done

say() { printf '[uac2-bench] %s\n' "$*"; }
run() {
  if (( DRY )); then printf '  DRY-RUN: %s\n' "$*"; else "$@"; fi
}
need_root() {
  if (( ! DRY )) && [[ $EUID -ne 0 ]]; then
    echo "Run with sudo: sudo $0 $CMD" >&2
    exit 1
  fi
}

udc_name() {
  local c=(/sys/class/udc/*)
  if (( ${#c[@]} != 1 )) || [[ ! -e "${c[0]}" ]]; then
    echo "Expected exactly one USB device controller (dwc2 in peripheral mode)" >&2
    return 1
  fi
  echo "${c[0]##*/}"
}

bound_gadget_udc() { # prints the UDC the bench gadget is bound to, or nothing
  [[ -f "$CFG/$GADGET/UDC" ]] && cat "$CFG/$GADGET/UDC" || true
}

status() {
  local u f
  u="$(udc_name 2>/dev/null || echo none)"
  say "controller: $u  state: $(cat /sys/class/udc/$u/state 2>/dev/null || echo ?)  function: $(cat /sys/class/udc/$u/function 2>/dev/null || echo ?)"
  if [[ -n "$(bound_gadget_udc)" ]]; then say "bench gadget '$GADGET' is BOUND"; else say "bench gadget not bound"; fi
  lsmod | grep -E '^(g_ether|usb_f_uac2|usb_f_ecm|usb_f_midi) ' | sed 's/^/  module: /' || true
  ip -br -4 addr show usb0 2>/dev/null | sed 's/^/  /' || true
  grep -H . /proc/asound/cards 2>/dev/null | sed 's/^/  alsa: /' | head -6 || true
  [[ -f "$STATE" ]] && { say "saved state:"; sed 's/^/  /' "$STATE"; }
  return 0
}

valid_mac() { # echo $1 if it is a colon-separated MAC, nothing otherwise
  if [[ "${1:-}" =~ ^([0-9A-Fa-f]{2}:){5}[0-9A-Fa-f]{2}$ ]]; then echo "$1"; fi
  return 0
}

load_modules() {
  modprobe libcomposite
  modprobe usb_f_ecm
  modprobe usb_f_uac2
  modprobe usb_f_midi
  mountpoint -q /sys/kernel/config || mount -t configfs configfs /sys/kernel/config
}

# Create the composite gadget in ConfigFS WITHOUT binding it to the controller.
# $1 = host MAC (may be empty), $2 = device MAC (may be empty)
build_gadget() {
  local host_addr="$1" dev_addr="$2"
  mkdir -p "$CFG/$GADGET"
  cd "$CFG/$GADGET"
  echo 0x1d6b > idVendor
  echo 0x0104 > idProduct
  echo 0x0200 > bcdUSB
  echo 0x0100 > bcdDevice
  mkdir -p strings/0x409
  echo "ZERO-OS" > strings/0x409/manufacturer
  echo "ZERO-OS Synth" > strings/0x409/product
  echo "000001" > strings/0x409/serialnumber

  mkdir -p functions/ecm.usb0
  if [[ -n "$host_addr" ]]; then echo "$host_addr" > functions/ecm.usb0/host_addr; fi
  if [[ -n "$dev_addr"  ]]; then echo "$dev_addr"  > functions/ecm.usb0/dev_addr; fi

  mkdir -p functions/uac2.usb0
  echo 0x3   > functions/uac2.usb0/p_chmask   # stereo playback (device -> host)
  echo 44100 > functions/uac2.usb0/p_srate
  echo 2     > functions/uac2.usb0/p_ssize    # S16_LE
  echo 0     > functions/uac2.usb0/c_chmask   # no host -> device audio
  mkdir -p functions/midi.usb0

  mkdir -p configs/c.1/strings/0x409
  echo "Ethernet + MIDI + UAC2 audio (bench)" > configs/c.1/strings/0x409/configuration
  echo 250 > configs/c.1/MaxPower
  ln -sfn "$CFG/$GADGET/functions/ecm.usb0"  configs/c.1/ecm.usb0
  ln -sfn "$CFG/$GADGET/functions/uac2.usb0" configs/c.1/uac2.usb0
  ln -sfn "$CFG/$GADGET/functions/midi.usb0" configs/c.1/midi.usb0
  cd /
}

# Unbind and delete the bench gadget (all best-effort, safe to call twice).
remove_gadget() {
  if [[ -d "$CFG/$GADGET" ]]; then
    cd "$CFG/$GADGET" 2>/dev/null && {
      echo "" > UDC 2>/dev/null || true
      rm -f configs/c.1/ecm.usb0 configs/c.1/uac2.usb0 configs/c.1/midi.usb0
      rmdir configs/c.1/strings/0x409 configs/c.1 2>/dev/null || true
      rmdir functions/ecm.usb0 functions/uac2.usb0 functions/midi.usb0 2>/dev/null || true
      rmdir strings/0x409 2>/dev/null || true
    }
    cd / && rmdir "$CFG/$GADGET" 2>/dev/null || true
  else
    say "bench gadget not present"
  fi
}

# Put g_ether back (same MACs / usb0 IPv4 as saved by `up`) if it is not loaded.
restore_g_ether() {
  if ! lsmod | grep -q '^g_ether '; then
    local host_addr="" dev_addr="" ipv4=""
    if [[ -f "$STATE" ]]; then source "$STATE"; fi
    host_addr="${HOST_ADDR:-}"; dev_addr="${DEV_ADDR:-}"; ipv4="${USB0_IPV4:-}"
    local opts=()
    if [[ -n "$host_addr" ]]; then opts+=("host_addr=$host_addr"); fi
    if [[ -n "$dev_addr"  ]]; then opts+=("dev_addr=$dev_addr"); fi
    modprobe g_ether "${opts[@]}"
    for _ in $(seq 1 20); do [[ -e /sys/class/net/usb0 ]] && break; sleep 0.5; done
    ip link set usb0 up 2>/dev/null || true
    if [[ -n "$ipv4" ]]; then
      sleep 3
      ip -4 -o addr show usb0 | grep -q "${ipv4%/*}" || ip addr add "$ipv4" dev usb0 || true
    fi
  fi
  rm -f "$STATE"
  systemctl stop zero-uac2-bench-revert.timer 2>/dev/null || true
}

# Called by the ERR trap of `_up`: a failed switch must never leave the board
# without a USB link, so tear the half-built gadget down and bring g_ether back.
rollback_up() {
  trap - ERR
  set +e +x
  say "ROLLBACK: removing the bench gadget and restoring g_ether"
  remove_gadget
  restore_g_ether
  say "rollback done (g_ether restored); see this log or: journalctl -u zero-uac2-bench-up"
}

do_up_internal() { # runs detached from the caller's SSH session
  # stdout/stderr go to the systemd journal (survives a reboot) AND to $LOG.
  exec > >(tee -a "$LOG") 2>&1
  say "up: $(date -Is)"
  PS4='+ [uac2-bench:${LINENO}] '
  set -xE
  trap 'rc=$?; set +x; say "FAILED rc=$rc at line $LINENO: $BASH_COMMAND"; rollback_up; exit $rc' ERR
  local udc; udc="$(udc_name)"
  if [[ -n "$(bound_gadget_udc)" ]]; then say "already bound"; return 0; fi

  local fn; fn="$(cat "/sys/class/udc/$udc/function" 2>/dev/null || true)"
  if [[ -n "$fn" && "$fn" != "g_ether" ]]; then
    say "controller is used by '$fn', refusing to unbind it"; return 1
  fi

  # Remember what the host-side USB Ethernet interface relies on.
  local host_addr="" dev_addr="" ipv4=""
  if [[ -r /sys/module/g_ether/parameters/host_addr ]]; then host_addr="$(cat /sys/module/g_ether/parameters/host_addr)"; fi
  if [[ -r /sys/module/g_ether/parameters/dev_addr ]]; then dev_addr="$(cat /sys/module/g_ether/parameters/dev_addr)"; fi
  if [[ -z "$dev_addr" && -r /sys/class/net/usb0/address ]]; then dev_addr="$(cat /sys/class/net/usb0/address)"; fi
  ipv4="$(ip -4 -o addr show usb0 2>/dev/null | awk '{print $4}' | head -1 || true)"
  # Unset g_ether parameters read back as the literal string "(null)": keep only real MACs.
  host_addr="$(valid_mac "$host_addr")"; dev_addr="$(valid_mac "$dev_addr")"
  if [[ -z "$dev_addr" && -r /sys/class/net/usb0/address ]]; then dev_addr="$(valid_mac "$(cat /sys/class/net/usb0/address)")"; fi
  # The host-side MAC of a randomly addressed g_ether is not readable on the Pi; take it
  # from the neighbour entry of the host that is talking to us over usb0 (our SSH peer).
  if [[ -z "$host_addr" ]]; then
    host_addr="$(valid_mac "$(ip -o neigh show dev usb0 2>/dev/null | awk '{for(i=1;i<NF;i++) if($i=="lladdr"){print $(i+1); exit}}')")"
  fi
  if [[ -z "$host_addr" || -z "$dev_addr" ]]; then
    say "WARNING: cannot read g_ether MAC addresses; the host Ethernet interface will get a new MAC/name"
  fi
  {
    echo "HOST_ADDR=$host_addr"
    echo "DEV_ADDR=$dev_addr"
    echo "USB0_IPV4=$ipv4"
  } > "$STATE"
  say "saved state: host=$host_addr dev=$dev_addr ipv4=$ipv4"

  # Load every module and build the whole gadget BEFORE letting go of g_ether,
  # so a missing module or a configfs error fails while the SSH link is intact.
  load_modules
  build_gadget "$host_addr" "$dev_addr"
  if [[ "$fn" == "g_ether" ]]; then modprobe -r g_ether; fi
  cd "$CFG/$GADGET"
  echo "$udc" > UDC
  cd /
  say "bound to $udc"

  # usb0 comes back (NetworkManager normally re-applies its profile); make sure.
  for _ in $(seq 1 20); do [[ -e /sys/class/net/usb0 ]] && break; sleep 0.5; done
  if [[ -e /sys/class/net/usb0 ]]; then
    ip link set usb0 up || true
    if [[ -n "$ipv4" ]] && ! ip -4 -o addr show usb0 | grep -q "${ipv4%/*}"; then
      sleep 3
      ip -4 -o addr show usb0 | grep -q "${ipv4%/*}" || ip addr add "$ipv4" dev usb0 || true
    fi
  fi
  trap - ERR
  set +x
  say "up done"
}

# Non-disruptive preflight: load the modules and create the full ConfigFS gadget
# but do NOT bind it, so g_ether and the SSH link are untouched. Then remove it.
do_check() {
  local rc=0
  say "check: loading modules and building the gadget without binding it"
  # errexit is ignored inside `&&`/`||`/`if` contexts, so run the steps in a plain
  # subshell with its own `set -e` and read its exit status afterwards.
  set +e
  ( set -e; load_modules; build_gadget 02:00:00:00:00:01 02:00:00:00:00:02 )  # locally administered sample MACs
  rc=$?
  set -e
  if (( rc == 0 )); then
    say "check OK: modules load, functions/config created ($(ls "$CFG/$GADGET/functions" | tr '\n' ' '))"
  else
    say "check FAILED (rc=$rc)"
  fi
  remove_gadget
  return $rc
}

do_down() {
  exec > >(tee -a "$LOG") 2>&1
  say "down: $(date -Is)"
  remove_gadget
  restore_g_ether
  say "down done"
}

case "$CMD" in
  status) status ;;
  up)
    need_root
    if (( DRY )); then
      say "plan: 1) save usb0 MACs + IPv4  2) ${REVERT_MIN:+arm revert timer ($REVERT_MIN min)}  3) modprobe -r g_ether"
      say "      4) ConfigFS gadget '$GADGET' = ecm.usb0 (same MACs) + uac2.usb0 (44.1 kHz S16 stereo playback) + midi.usb0"
      say "      5) bind controller, restore usb0 IPv4 if NetworkManager does not"
      run echo "would run: systemd-run --unit=zero-uac2-bench-up $SELF _up"
      exit 0
    fi
    if (( REVERT_MIN > 0 )); then
      systemd-run --quiet --collect --unit=zero-uac2-bench-revert --on-active="${REVERT_MIN}m" "$SELF" down
      say "dead-man revert armed: back to g_ether in $REVERT_MIN min (cancel: systemctl stop zero-uac2-bench-revert.timer)"
    fi
    say "switching; the USB link may drop for a few seconds. Log: $LOG"
    systemd-run --quiet --collect --unit=zero-uac2-bench-up "$SELF" _up
    ;;
  check) need_root; do_check ;;
  _up) need_root; do_up_internal ;;
  down) need_root; do_down ;;
  *) sed -n '2,25p' "$0"; exit 2 ;;
esac
