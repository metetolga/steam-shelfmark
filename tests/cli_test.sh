#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# End-to-end test of the steam-shelfmark CLI on generated files.
# usage: cli_test.sh <steam-shelfmark binary> <make_fixture binary>
# HOME points into a temp dir, so even default paths can't reach a real Steam
# folder or the user's saved edits.
set -eu

BIN=$1
FIXTURE=$2
T=$(mktemp -d "${TMPDIR:-/tmp}/cli_test.XXXXXX")
trap 'rm -rf "$T"' EXIT
export HOME="$T/home"
mkdir -p "$HOME"

VDF="$T/appinfo.vdf"
OV="$T/edits/overrides.json"
run() { "$BIN" -f "$VDF" --overrides "$OV" "$@"; }

fails=0
check() {  # check <description> <command...>: command must succeed
  desc=$1; shift
  if ! "$@" >/dev/null 2>&1; then echo "FAIL: $desc"; fails=$((fails + 1)); fi
}
has() { printf '%s' "$1" | grep -F -q -- "$2"; }

for version in 27 28 29; do
  rm -rf "$T/edits" "$T"/appinfo.vdf*
  "$FIXTURE" "$VDF" "$version"
  fresh=$(cksum < "$VDF")

  out=$(run list-overrides)
  check "v$version: no edits yet" has "$out" "no saved edits yet"

  out=$(run set-name 220 "HL2 (mine)" --dry-run)
  check "v$version: dry run shows change" has "$out" '"Half-Life 2" -> "HL2 (mine)"'
  check "v$version: dry run writes no appinfo" test "$(cksum < "$VDF")" = "$fresh"
  check "v$version: dry run writes no overrides" test ! -e "$OV"

  run set-name 220 "HL2 (mine)" >/dev/null
  run set-sortas 220 "AAA HL2" >/dev/null
  check "v$version: name set" test "$(run name 220)" = "HL2 (mine)"
  check "v$version: original recorded" grep -F -q '"name": "Half-Life 2"' "$OV"
  check "v$version: no-sortas original recorded" grep -F -q '"sortas": null' "$OV"
  check "v$version: backups made" test "$(ls "$T" | grep -c 'appinfo.vdf.bak-')" -eq 2
  check "v$version: no temp files left" test "$(ls -A "$T" "$T/edits" | grep -c '\.tmp-')" -eq 0
  check "v$version: binary hashes valid" run verify

  # Steam refreshes the app: the edits are gone from appinfo.vdf.
  "$FIXTURE" "$VDF" "$version"
  out=$(run list-overrides)
  check "v$version: overwrite detected" has "$out" "overwritten by Steam"
  out=$(run apply)
  check "v$version: apply restores" has "$out" "1 applied"
  check "v$version: name back" test "$(run name 220)" = "HL2 (mine)"
  check "v$version: sortas back" has "$(run dump 220)" '"sortas"  "AAA HL2"'
  out=$(run apply)
  check "v$version: re-apply is a no-op" has "$out" "nothing to do"

  # A hand-added edit for an app that isn't in the file is kept and reported.
  sed 's/"apps": {/"apps": { "999": { "name": "Ghost" },/' "$OV" > "$T/ov.tmp" && mv "$T/ov.tmp" "$OV"
  out=$(run apply)
  check "v$version: missing app reported" has "$out" "1 not in appinfo.vdf"
  check "v$version: missing app kept" grep -F -q '"999"' "$OV"

  # Remove the name only, then the rest.
  run remove 220 --name >/dev/null
  check "v$version: name restored" test "$(run name 220)" = "Half-Life 2"
  check "v$version: sortas kept" has "$(run dump 220)" '"sortas"  "AAA HL2"'
  run remove 220 >/dev/null
  check "v$version: sortas removed" test -z "$(run dump 220 | grep sortas || true)"
  check "v$version: 220 forgotten" test -z "$(grep -F '"220"' "$OV" || true)"
  run remove 999 >/dev/null
  check "v$version: missing app forgotten" grep -F -q '"apps": {}' "$OV"
done

# Errors: exit code and message.
"$FIXTURE" "$VDF" 29
check "unknown app is an error" sh -c "! '$BIN' -f '$VDF' --overrides '$OV' set-name 4242 x"
check "remove without saved edit is an error" sh -c "! '$BIN' -f '$VDF' --overrides '$OV' remove 70"
printf '{"version": 1, "apps": {"70": {"nmae": "x"}}}' > "$OV"
out=$(run apply 2>&1 || true)
check "bad overrides file names the problem" has "$out" 'overrides.json: /apps/70: unknown key "nmae"'
check "bad overrides file left alone" grep -F -q nmae "$OV"
out=$("$BIN" apply --bogus 2>&1 || true)
check "unknown option rejected" has "$out" "unknown option --bogus"

# The defaults resolved into the temp HOME, never a real one.
out=$("$BIN" --help 2>&1 || true)
check "default paths under test HOME" has "$out" "$HOME/Library/Application Support/steam-shelfmark/overrides.json"

if [ "$fails" -ne 0 ]; then echo "$fails CLI check(s) failed"; exit 1; fi
echo "all CLI tests passed"
