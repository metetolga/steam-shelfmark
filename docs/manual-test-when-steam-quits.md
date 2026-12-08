# Manual test: apply when Steam quits (milestone 5, step 5)

What this answers, which only a real Steam can:
1. When Steam's process (`steam_osx`) exits, has Steam finished writing `appinfo.vdf`?
   (`apply --when-steam-quits` waits for the process to exit, then until the file has
   been unchanged for a second, then applies.)
2. Does an edit applied in that moment survive Steam's next launch and quit?
3. Steam's bundle ID, which the macOS app will use to notice Steam quitting.

Unlike the earlier tests, this one **starts with Steam running**: that's the situation the
app will be in. Run everything from the repo root, after `cmake --build build`.

```sh
B=./build/steam-shelfmark
F="$HOME/Library/Application Support/Steam/appcache/appinfo.vdf"
$B --version             # steam-shelfmark 0.4.0 (or later)
```

## 0. Starting point (Steam running)
Start Steam if it isn't running, then:
```sh
cp "$F" ~/appinfo.vdf.before-step5     # your own safety copy
$B list-overrides
osascript -e 'id of app "Steam"'
```
Note what `list-overrides` shows (probably BG3's "[saved]" name from the last test).
For `osascript`, I expect `com.valvesoftware.steam`. Write down what it prints.

## 1. Save an edit while Steam runs
```sh
$B set-sortas 1086940 "ZZZ Baldur's Gate 3"
```
✅ Refused: `error: Steam is running. …` plus `To save the edit now and apply it once Steam has quit, add --save-only.`
```sh
$B set-sortas 1086940 "ZZZ Baldur's Gate 3" --save-only
$B list-overrides
```
✅ `saved …/overrides.json` and `pending: run \`steam-shelfmark apply\` once Steam has quit …`
✅ `list-overrides`: `1086940 (…): pending (run apply once Steam has quit)` and a note that Steam is running.

## 2. Wait for Steam to quit
In the same Terminal window:
```sh
$B apply --when-steam-quits
```
✅ It prints `Steam is running; waiting for it to quit (Ctrl-C to stop)...` and keeps waiting.

## 3. Quit Steam
Use **Steam → Quit Steam**. Watch the Terminal.

✅ Within a few seconds after Steam's window closes:
```
Steam has quit.
1086940   applied  …
  sortas: none -> "ZZZ Baldur's Gate 3"
1 applied, …
saved …/overrides.json
backup …/steam-shelfmark/backups/appinfo.vdf.bak-…
wrote …/appinfo.vdf
```
Note roughly how long it took after the window closed.

## 4. Check the file
```sh
$B list-overrides        # active, no longer pending
$B header 1086940        # both hashes "(= …)"
```

## 5. Does it survive Steam?
Start Steam:
- [ ] BG3 is at the **bottom** of the library list (sorted as "ZZZ…")

Quit Steam normally, wait a few seconds, then:
```sh
$B list-overrides        # still active
```

## 6. Clean up (Steam quit)
```sh
$B remove 1086940 --sortas
```
Keep or remove the "[saved]" name edit as you like (`$B remove 1086940 --name`).

## If something goes wrong
Quit Steam, then `cp ~/appinfo.vdf.before-step5 "$F"`. `$B backups` also lists the automatic backups.

**Send me:** the output of `osascript` (step 0), the Terminal output of steps 2–3 with the rough timing,
step 4's output, and the step 5 checkbox.
