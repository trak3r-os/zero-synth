#!/usr/bin/env bash
# ZERO-OS — test scripts/usb-mode.sh without root or hardware: a fake UDC directory stands in for
# /sys/class/udc and --dry-run never touches anything. Covers the settings-file parsing (the
# panel's `usb_mode=` line is untrusted input), idempotency, refusal on foreign controllers and
# the no-controller (standalone) case. Run via ctest.
set -euo pipefail

ROOT="${1:?usage: test_usb_mode.sh <repo-root>}"
SCRIPT="$ROOT/scripts/usb-mode.sh"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }

export ZERO_PANEL_CONF="$TMP/panel.conf" ZERO_UDC_DIR="$TMP/udc" ZERO_CFG="$TMP/cfg"
export ZERO_USB_MODE_STATE="$TMP/state" ZERO_USB_MODE_LOCK="$TMP/lock"
export ZERO_GADGET_SCRIPT="$TMP/FAKE-gadget-script-must-not-run"

fake_udc() { # $1 = function string ('' for none)
  rm -rf "$UDC"; mkdir -p "$TMP/udc/20980000.usb"
  printf '%s' "$1" > "$TMP/udc/20980000.usb/function"
}
UDC="$TMP/udc"
run() { bash "$SCRIPT" "$@" 2>&1; }

# 1. status reports active + requested; missing settings file means the safe default: ethernet.
fake_udc g_ether
OUT="$(run status)"
grep -q 'active: ethernet' <<<"$OUT" || fail "status: active mode not ethernet: $OUT"
grep -q 'requested (panel): ethernet' <<<"$OUT" || fail "status: default request is not ethernet: $OUT"

# 2. The panel's line is honoured only when it is exactly usb_mode=audio|ethernet.
printf 'brightness=80\nusb_mode=audio\nflip=0\n' > "$ZERO_PANEL_CONF"
grep -q 'requested (panel): audio' <<<"$(run status)" || fail "usb_mode=audio not read"
for bad in 'usb_mode=audio;reboot' 'usb_mode=AUDIO' 'usb_mode= audio' 'usb_mode=' 'xusb_mode=audio' '#usb_mode=audio'; do
  printf '%s\n' "$bad" > "$ZERO_PANEL_CONF"
  grep -q 'requested (panel): ethernet' <<<"$(run status)" || fail "malformed line '$bad' was not ignored"
done
printf 'usb_mode=audio\nusb_mode=ethernet\n' > "$ZERO_PANEL_CONF"      # last valid line wins
grep -q 'requested (panel): ethernet' <<<"$(run status)" || fail "last valid line did not win"
printf 'usb_mode=audio\n' > "$TMP/real.conf"; rm -f "$ZERO_PANEL_CONF"; ln -s "$TMP/real.conf" "$ZERO_PANEL_CONF"
grep -q 'requested (panel): ethernet' <<<"$(run status)" || fail "a symlinked settings file must be ignored"
rm -f "$ZERO_PANEL_CONF"

# 3. apply --dry-run plans ethernet -> audio and changes nothing.
printf 'usb_mode=audio\n' > "$ZERO_PANEL_CONF"
OUT="$(run apply --dry-run)" || fail "dry-run exited non-zero"
grep -q 'ethernet -> audio' <<<"$OUT" || fail "dry-run did not plan ethernet -> audio: $OUT"
grep -q 'modprobe -r g_ether' <<<"$OUT" || fail "dry-run plan misses unloading g_ether"
[[ "$(cat "$UDC/20980000.usb/function")" == "g_ether" ]] || fail "dry-run changed the controller"
[[ ! -e "$ZERO_USB_MODE_STATE" ]] || fail "dry-run wrote the state file"

# 4. Idempotent: the requested mode is already active.
fake_udc zero_os
OUT="$(run apply --dry-run)"; grep -q 'already in audio mode' <<<"$OUT" || fail "audio->audio not a no-op: $OUT"
printf 'usb_mode=ethernet\n' > "$ZERO_PANEL_CONF"
fake_udc g_ether
OUT="$(run apply --dry-run)"; grep -q 'already in ethernet mode' <<<"$OUT" || fail "ethernet->ethernet not a no-op: $OUT"

# 5. audio -> ethernet plan.
fake_udc zero_os
OUT="$(run apply --dry-run)"; grep -q 'audio -> ethernet' <<<"$OUT" || fail "no audio -> ethernet plan: $OUT"

# 6. Explicit subcommands.
fake_udc g_ether
OUT="$(run audio --dry-run)"; grep -q 'ethernet -> audio' <<<"$OUT" || fail "'audio' subcommand did not plan the switch"
OUT="$(run ethernet --dry-run)"; grep -q 'already in ethernet mode' <<<"$OUT" || fail "'ethernet' subcommand not idempotent"

# 7. Never unbinds a controller used by something else (e.g. the uac2-bench gadget).
fake_udc zero_uac2_bench
printf 'usb_mode=audio\n' > "$ZERO_PANEL_CONF"
if OUT="$(run apply --dry-run)"; then fail "foreign controller was not refused"; fi
grep -q "refusing to unbind" <<<"$OUT" || fail "no refusal message: $OUT"

# 8. No controller (profile=standalone): nothing to do, success.
rm -rf "$UDC"; mkdir -p "$UDC"
OUT="$(run apply --dry-run)" || fail "no-controller case exited non-zero"
grep -q 'no USB device controller' <<<"$OUT" || fail "no-controller message missing: $OUT"

# 9. Real runs need root; unknown commands and options are rejected.
if [[ $EUID -ne 0 ]]; then
  if run apply >/dev/null; then fail "non-root apply should have been refused"; fi
fi
if run frobnicate >/dev/null; then fail "unknown command accepted"; fi
if run apply --bogus >/dev/null; then fail "unknown option accepted"; fi

echo "usb-mode tests passed"
