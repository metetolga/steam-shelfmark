# Manual test: saved edits (`apply`, `list-overrides`, `remove`) with Baldur's Gate 3

What this answers: are edits saved and reapplied correctly against a real
Steam, and does `remove` put the original back?

We can't make Steam re-download BG3's data on demand. So "Steam overwrote our
edits" is simulated by copying a clean `appinfo.vdf` (taken in step 0) back into place.

Run every command from the repo root, after `cmake --build build`.

```sh
B=./build/steam-shelfmark
F="$HOME/Library/Application Support/Steam/appcache/appinfo.vdf"
OV="$HOME/Library/Application Support/steam-shelfmark/overrides.json"
```

## 0. Start clean
Quit Steam completely (**Steam → Quit Steam**), check `pgrep -x steam_osx` prints nothing.

If the earlier sortas test is still in effect (`$B dump 1086940 | grep sortas` prints
`"ZZZ Baldur's Gate 3"`), tell the tool what the original was by writing the edit file
by hand, then remove the edit:
```sh
mkdir -p "$(dirname "$OV")"
printf '%s\n' '{"version": 1, "apps": {"1086940": {"sortas": "ZZZ Baldur'"'"'s Gate 3", "original": {"sortas": null}}}}' > "$OV"
$B list-overrides        # 1086940: active, sortas "ZZZ…" (original: none)
$B remove 1086940        # sortas: "ZZZ…" -> none (original restored)
```
Then:
```sh
$B name 1086940                        # Baldur's Gate 3
$B dump 1086940 | grep sortas          # nothing
cp "$F" ~/appinfo.vdf.clean            # the "Steam overwrote it" copy for step 5
```

## 1. Save two edits
```sh
$B set-name 1086940 "Baldur's Gate 3 [saved]" --dry-run   # would save + would write, nothing written
$B set-name 1086940 "Baldur's Gate 3 [saved]"
$B set-sortas 1086940 "ZZZ Baldur's Gate 3"
cat "$OV"                # name, sortas, original {name "Baldur's Gate 3", sortas null}
$B list-overrides        # active
```

## 2. Refuses while Steam is running
Start Steam, wait for the library, then:
```sh
cp "$OV" ~/overrides.before
$B set-name 1086940 "should not happen"   # error: Steam is running…, exit 1
cmp "$OV" ~/overrides.before && echo "edits file unchanged"
$B list-overrides        # works; ends with "note: Steam is running…"
```
- [ ] library shows "Baldur's Gate 3 [saved]" at the bottom of the list

Quit Steam.

## 3. Survives Steam's rewrite
```sh
$B list-overrides        # still active
```

## 4. Nothing to do when nothing changed
```sh
$B apply                 # "already in effect", "nothing to do"; no new backup
```

## 5. Simulated Steam overwrite, then apply
```sh
cp ~/appinfo.vdf.clean "$F"
$B list-overrides        # overwritten by Steam (run apply); now: "Baldur's Gate 3" / none
$B apply --dry-run       # 1 applied, would write; nothing written
$B apply                 # 1 applied; backup + wrote
$B list-overrides        # active
```
Start Steam:
- [ ] "Baldur's Gate 3 [saved]" again, at the bottom

Quit Steam.

## 6. Remove one field, then the rest
```sh
$B remove 1086940 --sortas    # sortas: "ZZZ…" -> none (original restored)
cat "$OV"                     # only the name edit left
$B remove 1086940             # name: "…[saved]" -> "Baldur's Gate 3" (original restored)
$B list-overrides             # no saved edits
```
Start Steam:
- [ ] "Baldur's Gate 3", back in its normal place

## Restore if anything goes wrong
With Steam quit: `cp ~/appinfo.vdf.clean "$F"` (or any `appinfo.vdf.bak-*` next to it),
and `rm "$OV"` to forget all saved edits.

Send me the output of steps 1, 2 and 5, and the three checkboxes.
