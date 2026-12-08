#!/usr/bin/env bash
# ZERO-OS — test scripts/set-profile.sh against a temp copy of config.txt
# (dry-run diff, apply, idempotency, timestamped backups). No root needed:
# ZERO_BOOT_DIR / ZERO_CONF_FILE redirect the targets. Run via ctest.
set -euo pipefail

ROOT="${1:?usage: test_set_profile.sh <repo-root>}"
SCRIPT="$ROOT/scripts/set-profile.sh"
FIXTURE="$ROOT/tests/fixtures/boot"

TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

fail() { echo "FAIL: $*" >&2; exit 1; }

setup() {
  rm -rf "$TMP/boot" "$TMP/zero-os.conf"
  mkdir -p "$TMP/boot"
  cp "$FIXTURE/config.txt" "$TMP/boot/config.txt"
  cp "$FIXTURE/cmdline.txt" "$TMP/boot/cmdline.txt"
  printf '# zero-os env\nZERO_ENGINE=westcoast\n' > "$TMP/zero-os.conf"
  export ZERO_BOOT_DIR="$TMP/boot" ZERO_CONF_FILE="$TMP/zero-os.conf"
}

# 1. Dry-run (default) prints a diff and changes nothing.
setup
OUT="$(bash "$SCRIPT" standalone)" || fail "dry-run exited non-zero"
echo "$OUT" | grep -q 'dr_mode=host' || fail "dry-run diff does not show dr_mode=host"
echo "$OUT" | grep -q 'dry-run: nothing written' || fail "dry-run did not say nothing was written"
cmp -s "$FIXTURE/config.txt" "$TMP/boot/config.txt" || fail "dry-run modified config.txt"
[[ -z "$(ls "$TMP/boot" | grep bak)" ]] || fail "dry-run created backups"

# 2. Apply: writes the marked block, profile line, and timestamped backups.
setup
OUT="$(bash "$SCRIPT" --apply standalone)" || fail "apply exited non-zero"
grep -q 'dtoverlay=dwc2,dr_mode=host' "$TMP/boot/config.txt" || fail "config.txt missing host overlay"
grep -q 'dtoverlay=vc4-kms-v3d' "$TMP/boot/config.txt" || fail "unrelated config.txt lines were touched"
grep -q 'max_framebuffers=2' "$TMP/boot/config.txt" || fail "unrelated config.txt lines were touched"
cmp -s "$FIXTURE/cmdline.txt" "$TMP/boot/cmdline.txt" || fail "cmdline.txt was modified"
[[ -n "$(ls "$TMP/boot" | grep -E 'config\.txt\.bak\.zero-os\.[0-9]+')" ]] || fail "no config.txt backup"
[[ -n "$(ls "$TMP/boot" | grep -E 'cmdline\.txt\.bak\.zero-os\.[0-9]+')" ]] || fail "no cmdline.txt backup"
grep -q '^profile=standalone$' "$TMP/zero-os.conf" || fail "conf profile line not set"
grep -q '^ZERO_ENGINE=westcoast$' "$TMP/zero-os.conf" || fail "conf: unrelated line touched"
echo "$OUT" | grep -q 'REBOOT REQUIRED' || fail "apply did not print the reboot notice"

# 3. Idempotency: applying the same profile again changes nothing, no new backups.
BEFORE_BAKS="$(ls "$TMP/boot" | grep -c bak)"
OUT="$(bash "$SCRIPT" --apply standalone)" || fail "second apply exited non-zero"
echo "$OUT" | grep -q 'already active' || fail "second apply did not report idempotency"
AFTER_BAKS="$(ls "$TMP/boot" | grep -c bak)"
[[ "$BEFORE_BAKS" == "$AFTER_BAKS" ]] || fail "second apply created new backups"
grep -q 'dtoverlay=dwc2,dr_mode=host' "$TMP/boot/config.txt" || fail "block lost after re-apply"

# 4. Switch back to audioface: block becomes peripheral, still one block only.
OUT="$(bash "$SCRIPT" --apply audioface)" || fail "switch to audioface failed"
grep -q 'dtoverlay=dwc2,dr_mode=peripheral' "$TMP/boot/config.txt" || fail "peripheral overlay missing"
[[ "$(grep -c 'dtoverlay=dwc2' "$TMP/boot/config.txt")" == "1" ]] || fail "duplicate dwc2 overlay lines"
grep -q '^profile=audioface$' "$TMP/zero-os.conf" || fail "conf profile not switched back"

# 5. Dry-run against an already-active profile: no diff output, exit 0.
OUT="$(bash "$SCRIPT" --dry-run audioface)" || fail "dry-run on active profile failed"
echo "$OUT" | grep -q 'already active' || fail "dry-run on active profile should be a no-op"

# 6. Invalid arguments are rejected.
bash "$SCRIPT" --apply bogus >/dev/null 2>&1 && fail "invalid profile accepted" || true
bash "$SCRIPT" >/dev/null 2>&1 && fail "missing profile accepted" || true

echo "PASS: set-profile.sh dry-run/apply/idempotency/backup tests"
