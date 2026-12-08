#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# End-to-end test of the steam-shelfmark CLI on generated files.
# usage: cli_test.sh <steam-shelfmark binary> <make_fixture binary> [man page] [VERSION file] [fake_process binary]
# HOME points into a temp dir, so even default paths can't reach a real Steam
# folder or the user's saved edits.
set -eu

BIN=$1
FIXTURE=$2
MANPAGE=${3:-}
VERSION_FILE=${4:-}
FAKE_PROCESS=${5:-}
T=$(mktemp -d "${TMPDIR:-/tmp}/cli_test.XXXXXX")
steam_pid=
trap '[ -n "$steam_pid" ] && kill "$steam_pid" 2>/dev/null; rm -rf "$T"' EXIT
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
code() { "$@" >/dev/null 2>&1 && echo 0 || echo $?; }  # exit status of a command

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

# list --games: only games and demos.
"$FIXTURE" "$T/mixed.vdf" 29 mixed
out=$("$BIN" list --games -f "$T/mixed.vdf")
check "list --games" test "$out" = "$(printf '70\tHalf-Life\n220\tHalf-Life 2\n380\tHL2 Episode One Demo')"
check "list without --games shows all" test "$("$BIN" list -f "$T/mixed.vdf" | wc -l | tr -d ' ')" -eq 4
check "list --games with a filter" test "$("$BIN" list --games demo -f "$T/mixed.vdf")" = "$(printf '380\tHL2 Episode One Demo')"

# --save-only: pending edits, applied later; queued restores.
"$FIXTURE" "$VDF" 29
fresh=$(cksum < "$VDF")
printf '{"version": 1, "apps": {"70": {"name": "Old", "original": {"name": "Half-Life"}}}}' > "$OV"
out=$(run set-name 220 "HL2 (later)" --save-only)
check "save-only says pending" has "$out" "pending: run \`steam-shelfmark apply\`"
check "save-only leaves appinfo alone" test "$(cksum < "$VDF")" = "$fresh"
check "version-1 file upgraded" grep -F -q '"version": 3' "$OV"
check "version-1 entry kept" grep -F -q '"Old"' "$OV"
check "pending flag saved" grep -F -q '"pending": true' "$OV"
out=$(run list-overrides)
check "list shows pending" has "$out" "220 (Half-Life 2): pending (run apply once Steam has quit)"
out=$(run apply)
check "apply applies pending" test "$(run name 220)" = "HL2 (later)"
check "pending cleared" sh -c "! grep -F -q '\"pending\"' '$OV'"
out=$(run remove 220 --save-only)
check "remove --save-only queues restore" has "$out" '"HL2 (later)" -> "Half-Life 2" on the next apply (restore queued)'
check "restore queued in file" grep -F -q '"restore"' "$OV"
check "list shows restore queued" has "$(run list-overrides)" "restore queued"
run apply >/dev/null
check "queued restore applied" test "$(run name 220)" = "Half-Life 2"

# Two CLI processes writing at the same time: the lock serializes them, so
# no edit is lost (each reads the saved edits and appinfo.vdf under the lock).
"$FIXTURE" "$VDF" 29
rm -f "$OV" "$T"/appinfo.vdf.bak-*
writer() {  # writer <appid> <prefix>
  i=0
  while [ $i -lt 20 ]; do run set-name "$1" "$2 $i" >/dev/null || echo "FAIL: writer $1 step $i"; i=$((i + 1)); done
}
writer 70 A > "$T/w1.log" 2>&1 &
p1=$!
writer 220 B > "$T/w2.log" 2>&1 &
p2=$!
wait $p1 $p2
check "concurrent writers: no errors" test ! -s "$T/w1.log" -a ! -s "$T/w2.log"
check "concurrent writers: app 70 final" test "$(run name 70)" = "A 19"
check "concurrent writers: app 220 final" test "$(run name 220)" = "B 19"
check "concurrent writers: both edits saved" sh -c "grep -F -q '\"A 19\"' '$OV' && grep -F -q '\"B 19\"' '$OV'"
check "concurrent writers: file valid" run verify

# Backups: listed newest first; only the newest 10 kept.
"$FIXTURE" "$VDF" 29
rm -f "$OV" "$T"/appinfo.vdf.bak-*
out=$(run backups)
check "no backups yet" has "$out" "no backups of $VDF yet"
i=0
while [ $i -lt 12 ]; do run set-name 70 "HL $i" >/dev/null; i=$((i + 1)); done
check "only 10 backups kept" test "$(ls "$T" | grep -c '^appinfo.vdf.bak-')" -eq 10
out=$(run backups)
check "backups listed" has "$out" "newest first"
check "restore hint" has "$out" "cp \"$T/appinfo.vdf.bak-"
newest=$(printf '%s\n' "$out" | sed -n '2s/^  \(.*\)  ([0-9]* KB)$/\1/p')
check "newest backup listed first" test -n "$newest"
check "newest backup has the previous name" test "$("$BIN" name 70 -f "$newest")" = "HL 10"
check "backups works on a broken appinfo.vdf" sh -c "printf junk > '$T/broken.vdf' && '$BIN' backups -f '$T/broken.vdf' >/dev/null"

# Steam's own file (faked under the test HOME): backups go to our folder, and
# old ones next to appinfo.vdf are pointed out. Read-only, so no Steam check.
steam="$HOME/Library/Application Support/Steam/appcache"
mkdir -p "$steam"
"$FIXTURE" "$steam/appinfo.vdf" 29
: > "$steam/appinfo.vdf.bak-20260101-000000"
out=$("$BIN" --overrides "$OV" backups)
check "steam backups go to our folder" has "$out" "they go to $HOME/Library/Application Support/steam-shelfmark/backups"
check "old backups next to appinfo.vdf pointed out" has "$out" "1 older backup(s) next to appinfo.vdf"
rm -rf "$HOME/Library/Application Support/Steam"

# Usage errors: exit 2 with a specific message; help and version: exit 0.
check "--version" has "$("$BIN" --version)" "steam-shelfmark "
if [ -n "$VERSION_FILE" ]; then
  check "--version matches VERSION" test "$("$BIN" --version)" = "steam-shelfmark $(cat "$VERSION_FILE")"
fi
check "help exits 0" test "$(code "$BIN" --help)" -eq 0
check "help <command>" has "$("$BIN" help set-name)" "usage: steam-shelfmark set-name <appid> <name> [--save-only] [--dry-run]"
check "<command> --help" has "$("$BIN" remove --help)" "--name|--sortas"
check "no arguments exits 2" test "$(code "$BIN")" -eq 2
usage() {  # usage <expected message> <args...>: exit 2 and the message on stderr
  msg=$1; shift
  out=$("$BIN" -f "$VDF" --overrides "$OV" "$@" 2>&1 >/dev/null) && return 1
  [ "$(code "$BIN" -f "$VDF" --overrides "$OV" "$@")" -eq 2 ] && has "$out" "$msg"
}
check "too many args" usage "list-overrides takes no arguments" list-overrides extra
check "too few args" usage "set-name needs <appid> <name>" set-name 70
check "unquoted name" usage "quote names with spaces" set-name 70 Half Life
check "unknown command" usage "did you mean 'list'?" lsit
check "option not for command" usage "info doesn't take --dry-run" info --dry-run
check "both field flags" usage "not both" remove 70 --name --sortas
check "dry-run and save-only together rejected" usage "give --dry-run or --save-only, not both" set-name 70 x --save-only --dry-run
check "save-only only for set/remove" usage "apply doesn't take --save-only" apply --save-only
check "--games only for list" usage "info doesn't take --games" info --games
check "--when-steam-quits only for apply" usage "list doesn't take --when-steam-quits" list --when-steam-quits
check "--when-steam-quits not with --dry-run" usage "not both" apply --when-steam-quits --dry-run
check "missing option value" usage "-f needs a path" info -f
check "runtime error exits 1" test "$(code "$BIN" -f "$VDF" --overrides "$OV" name 4242)" -eq 1
"$FIXTURE" "$VDF" 29
rm -f "$OV"
run set-name 70 -- "-Half-Life-" >/dev/null
check "-- allows a name starting with -" test "$(run name 70)" = "-Half-Life-"

# Errors reading appinfo.vdf, and app ids: clear messages, exit 1 (usage: 2).
err() {  # err <expected status> <expected message> <args...>
  want=$1 msg=$2; shift 2
  out=$("$BIN" --overrides "$OV" "$@" 2>&1) && return 1
  [ "$(code "$BIN" --overrides "$OV" "$@")" -eq "$want" ] && has "$out" "$msg"
}
check "default file missing" err 1 "Is Steam installed" info
check "given file missing" err 1 "no such file: $T/nope.vdf" info -f "$T/nope.vdf"
printf 'hello' > "$T/junk.vdf"
check "not an appinfo.vdf" err 1 "not a Steam appinfo.vdf this tool can read: unknown appinfo.vdf format 0x6c6c6568" info -f "$T/junk.vdf"
head -c 40 "$VDF" > "$T/cut.vdf"
check "truncated file" err 1 "not a Steam appinfo.vdf this tool can read" info -f "$T/cut.vdf"
if [ "$(id -u)" -ne 0 ]; then
  chmod 000 "$T/junk.vdf"
  check "unreadable file" err 1 "Permission denied" info -f "$T/junk.vdf"
  chmod 600 "$T/junk.vdf"
fi
check "app id with junk" err 2 "'70abc' is not an app id" name 70abc -f "$VDF"
check "app id hint points at command help" err 2 "see: steam-shelfmark help set-name" set-name 0 x -f "$VDF"
check "unknown app says how to find ids" err 1 "find app ids with: steam-shelfmark list" name 4242 -f "$VDF"

# Every command in the help also has its own help page.
for cmd in $("$BIN" --help | sed -n 's/^  \([a-z][a-z-]*\) .*/\1/p'); do
  check "help $cmd" test "$(code "$BIN" help "$cmd")" -eq 0
done

# A fake Steam: a process of our own, named in SHELFMARK_STEAM_PROCESS_NAME,
# and the fixture at Steam's default path under the test HOME.
if [ -n "$FAKE_PROCESS" ]; then
  steam_dir="$HOME/Library/Application Support/Steam/appcache"
  mkdir -p "$steam_dir"
  "$FIXTURE" "$steam_dir/appinfo.vdf" 29
  rm -f "$OV"
  fake_name="fsteam$$"
  cp "$FAKE_PROCESS" "$T/$fake_name"
  export SHELFMARK_STEAM_PROCESS_NAME="$fake_name"
  "$T/$fake_name" 120 &
  steam_pid=$!
  def() { "$BIN" --overrides "$OV" "$@"; }  # Steam's own (fake) appinfo.vdf

  out=$(def set-name 70 "HL (later)" 2>&1) && echo "FAIL: write allowed while Steam runs"
  check "refused while Steam runs" has "$out" "Steam is running"
  check "refusal suggests --save-only" has "$out" "add --save-only"
  check "refused write left the file alone" test "$(def name 70)" = "Half-Life"
  check "save-only allowed while Steam runs" def set-name 70 "HL (later)" --save-only
  check "list notes Steam is running" has "$(def list-overrides 2>&1 >/dev/null)" "Steam is running"

  def apply --when-steam-quits > "$T/wait.log" 2>&1 &
  apply_pid=$!
  sleep 1.5
  check "apply waits while Steam runs" kill -0 "$apply_pid"
  check "apply says it waits" grep -F -q "waiting for it to quit" "$T/wait.log"
  check "nothing applied yet" test "$(def name 70)" = "Half-Life"

  kill "$steam_pid"
  wait "$steam_pid" 2>/dev/null || true  # (it was killed; that's the point)
  steam_pid=
  i=0
  while kill -0 "$apply_pid" 2>/dev/null && [ $i -lt 150 ]; do sleep 0.1; i=$((i + 1)); done
  apply_status=0
  wait "$apply_pid" || apply_status=$?
  check "apply finished after Steam quit" test "$apply_status" -eq 0
  check "apply noticed the quit" grep -F -q "Steam has quit." "$T/wait.log"
  check "edit applied after Steam quit" test "$(def name 70)" = "HL (later)"
  check "no longer pending" sh -c "! grep -F -q '\"pending\"' '$OV'"
  check "Steam's file backed up into our folder" \
    test -n "$(ls "$HOME/Library/Application Support/steam-shelfmark/backups" 2>/dev/null)"

  # Steam not running: applies right away.
  def set-name 70 "HL again" --save-only >/dev/null
  out=$(def apply --when-steam-quits)
  check "no wait when Steam isn't running" sh -c "! printf '%s' \"\$1\" | grep -F -q waiting" _ "$out"
  check "applied right away" test "$(def name 70)" = "HL again"
  unset SHELFMARK_STEAM_PROCESS_NAME
  rm -rf "$HOME/Library/Application Support/Steam"
fi

# The man page documents every command and is well-formed.
if [ -n "$MANPAGE" ]; then
  for cmd in $("$BIN" --help | sed -n 's/^  \([a-z][a-z-]*\) .*/\1/p'); do
    check "man page documents $cmd" grep -q "^\.It Cm $cmd\( \|$\)" "$MANPAGE"
  done
  if command -v mandoc >/dev/null 2>&1; then
    check "man page lints clean" mandoc -Tlint -Wwarning "$MANPAGE"
  fi
fi

# The defaults resolved into the temp HOME, never a real one.
out=$("$BIN" --help 2>&1 || true)
check "default paths under test HOME" has "$out" "$HOME/Library/Application Support/steam-shelfmark/overrides.json"

if [ "$fails" -ne 0 ]; then echo "$fails CLI check(s) failed"; exit 1; fi
echo "all CLI tests passed"
