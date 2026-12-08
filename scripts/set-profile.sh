#!/usr/bin/env bash
# ZERO-OS — switch the Pi Zero OTG profile between USB gadget (Audioface host)
# and USB host (standalone, Tracker as USB device).
#
# Usage:
#   scripts/set-profile.sh [--dry-run] <audioface|standalone>   (default: --dry-run)
#   scripts/set-profile.sh --apply <audioface|standalone>       (writes + reboot notice)
#
# What it changes (and nothing else):
#   * the marked profile block in $BOOT_DIR/config.txt
#       # >>> zero-os profile >>>
#       dtoverlay=dwc2,dr_mode=peripheral   # audioface  (Pi Zero = USB gadget)
#       dtoverlay=dwc2,dr_mode=host         # standalone (Pi Zero = USB host)
#       # <<< zero-os profile <<<
#   * the `profile=` line in $CONF_FILE (/etc/zero-os/zero-os.conf)
# Before any write it stores timestamped backups:
#   $BOOT_DIR/config.txt.bak.zero-os.<unix-ts> and cmdline.txt.bak.zero-os.<unix-ts>
# cmdline.txt itself is backed up but never modified by this script.
#
# Idempotent: running it twice with the same profile changes nothing and exits 0.
# A reboot is REQUIRED after --apply (dwc2 role is fixed at boot); this script
# never reboots by itself.
#
# Test hooks: ZERO_BOOT_DIR and ZERO_CONF_FILE redirect the target paths so the
# dry-run/apply logic can be exercised against a temp copy without root.
set -euo pipefail

BOOT_DIR="${ZERO_BOOT_DIR:-/boot/firmware}"
CONF_FILE="${ZERO_CONF_FILE:-/etc/zero-os/zero-os.conf}"
CONFIG_TXT="$BOOT_DIR/config.txt"
CMDLINE_TXT="$BOOT_DIR/cmdline.txt"

MODE="dry-run"
PROFILE=""
for arg in "$@"; do
  case "$arg" in
    --dry-run) MODE="dry-run" ;;
    --apply)   MODE="apply" ;;
    audioface|standalone) PROFILE="$arg" ;;
    -h|--help) sed -n '2,20p' "$0"; exit 0 ;;
    *) echo "unknown argument: $arg (expected --dry-run|--apply and audioface|standalone)" >&2; exit 2 ;;
  esac
done
if [[ -z "$PROFILE" ]]; then
  echo "usage: $0 [--dry-run|--apply] <audioface|standalone>" >&2
  exit 2
fi

if [[ "$MODE" == "apply" && "$BOOT_DIR" == "/boot/firmware" && $EUID -ne 0 ]]; then
  echo "Run with sudo: sudo $0 --apply $PROFILE" >&2
  exit 1
fi

case "$PROFILE" in
  audioface)  DR_MODE="peripheral" ;;
  standalone) DR_MODE="host" ;;
esac

BLOCK_BEGIN="# >>> zero-os profile >>>"
BLOCK_END="# <<< zero-os profile <<<"

# --- current profile: config.txt block wins, then the conf file ---
current_from_config_txt() {
  [[ -f "$CONFIG_TXT" ]] || return 1
  awk -v begin="$BLOCK_BEGIN" -v end="$BLOCK_END" '
    $0 == begin { inside=1; next }
    $0 == end   { inside=0 }
    inside && /dtoverlay=dwc2,dr_mode=/ {
      if (match($0, /dr_mode=(peripheral|host)/)) {
        mode = substr($0, RSTART+8, RLENGTH-8)
        print (mode == "host") ? "standalone" : "audioface"
      }
    }' "$CONFIG_TXT" | tail -1
}
current_from_conf() {
  [[ -f "$CONF_FILE" ]] || return 1
  sed -n 's/^profile=\(audioface\|standalone\).*/\1/p' "$CONF_FILE" | tail -1
}
CURRENT="$(current_from_config_txt || true)"
[[ -z "$CURRENT" ]] && CURRENT="$(current_from_conf || true)"
[[ -z "$CURRENT" ]] && CURRENT="(unset; default audioface)"

echo "current profile: $CURRENT"
echo "requested profile: $PROFILE ($MODE)"

if [[ "$CURRENT" == "$PROFILE" ]]; then
  echo "Profile '$PROFILE' is already active — nothing to do (idempotent)."
  exit 0
fi

# --- build the new config.txt content (only the marked block changes) ---
if [[ -f "$CONFIG_TXT" ]]; then
  NEW_CONFIG="$(mktemp)"
  if awk -v begin="$BLOCK_BEGIN" -v end="$BLOCK_END" -v dr="dtoverlay=dwc2,dr_mode=$DR_MODE" '
    BEGIN { inblock=0; emitted=0 }
    $0 == begin { inblock=1; print begin; print dr; emitted=1; next }
    $0 == end   { print end; inblock=0; next }
    inblock { next }
    { print }
    END { if (!emitted) { print begin; print dr; print end } }
  ' "$CONFIG_TXT" > "$NEW_CONFIG"; then :; else rm -f "$NEW_CONFIG"; exit 1; fi
else
  NEW_CONFIG="$(mktemp)"
  { echo "$BLOCK_BEGIN"; echo "dtoverlay=dwc2,dr_mode=$DR_MODE"; echo "$BLOCK_END"; } > "$NEW_CONFIG"
fi
# Warn (never touch) about unmarked dwc2 overlays outside our block.
if grep -n 'dtoverlay=dwc2' "$CONFIG_TXT" 2>/dev/null | grep -v 'dr_mode=' >/dev/null; then
  echo "WARNING: unmarked dtoverlay=dwc2 line(s) exist outside the zero-os block; left untouched." >&2
fi

# --- build the new conf content (only the profile= line changes) ---
NEW_CONF="$(mktemp)"
if [[ -f "$CONF_FILE" ]]; then
  awk -v p="$PROFILE" '
    BEGIN { done=0 }
    /^profile=/ { if (!done) { print "profile=" p; done=1 } next }
    { print }
    END { if (!done) print "profile=" p }
  ' "$CONF_FILE" > "$NEW_CONF"
else
  echo "profile=$PROFILE" > "$NEW_CONF"
fi

# --- report the exact diff ---
show_diff() {
  local label="$1" old="$2" new="$3"
  if [[ ! -e "$old" && ! -e "$new" ]]; then return; fi
  if [[ -f "$old" ]] && cmp -s "$old" "$new"; then
    echo "--- $label: unchanged"
  else
    diff -u --label "$label (current)" --label "$label (new)" "$old" "$new" || true
  fi
}
echo "--- planned changes ---"
show_diff "$CONFIG_TXT" "$CONFIG_TXT" "$NEW_CONFIG"
show_diff "$CONF_FILE" "$CONF_FILE" "$NEW_CONF"

if [[ "$MODE" == "dry-run" ]]; then
  echo "--- dry-run: nothing written. Re-run with --apply to make these changes,"
  echo "    then reboot (sudo reboot). The dwc2 role is fixed at boot."
  rm -f "$NEW_CONFIG" "$NEW_CONF"
  exit 0
fi

# --- apply: timestamped backups first, then atomic replace ---
TS="$(date +%s)"
mkdir -p "$BOOT_DIR" "$(dirname "$CONF_FILE")"
for f in "$CONFIG_TXT" "$CMDLINE_TXT"; do
  if [[ -f "$f" ]]; then
    cp -a "$f" "$f.bak.zero-os.$TS"
    echo "backed up $f -> $f.bak.zero-os.$TS"
  fi
done
if [[ -f "$CONF_FILE" ]]; then
  cp -a "$CONF_FILE" "$CONF_FILE.bak.zero-os.$TS"
  echo "backed up $CONF_FILE -> $CONF_FILE.bak.zero-os.$TS"
fi
install -m 0644 "$NEW_CONFIG" "$CONFIG_TXT"
install -m 0644 "$NEW_CONF" "$CONF_FILE"
rm -f "$NEW_CONFIG" "$NEW_CONF"
echo "profile '$PROFILE' applied (dwc2 dr_mode=$DR_MODE)."
echo "REBOOT REQUIRED: sudo reboot"
