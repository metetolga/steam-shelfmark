# Manual test: `set-name` on Baldur's Gate 3 (app 1086940)

> Since milestone 3, `set-name` and `set-sortas` also save the edit to
> `~/Library/Application Support/steam-shelfmark/overrides.json`; undo with `remove`.

What this answers: does Steam accept a renamed entry whose text hash we recomputed
(option 1), or does it throw the edit away and download the data again?

Note: BG3's stored text hash (`8951555c…`) is one of the entries we *can't* reproduce
(we compute `3a218302…`). So after the rename, its text hash is guaranteed to differ
from what Steam's server sent.

Run every command from the repo root, after `cmake --build build`.

```sh
B=./build/steam-shelfmark
F="$HOME/Library/Application Support/Steam/appcache/appinfo.vdf"
```

## 0. Safety copy (your own, outside Steam's folder)
Quit Steam completely (**Steam → Quit Steam**, not just closing the window), then:
```sh
pgrep -x steam_osx || echo "Steam is not running"
cp "$F" ~/appinfo.vdf.manual-baseline
shasum "$F"
```

## 1. Baseline
```sh
$B name 1086940          # Baldur's Gate 3
$B header 1086940        # note lastUpdated, changeNumber, text hash
$B verify                # binary 213/213 (or N/N)
```

## 2. It refuses while Steam is running
Start Steam and wait for the library to load, then:
```sh
$B set-name 1086940 "Baldur's Gate 3 [shelfmark test]"   # expect: "error: Steam is running…", exit 1
shasum "$F"                                            # unchanged from step 0
ls "$(dirname "$F")" | grep appinfo.vdf.bak            # no new backup
```
Expected: an error and no change to the file.
Now quit Steam (Steam → Quit Steam) and confirm `pgrep -x steam_osx` prints nothing.

## 3. Dry run, then rename
```sh
$B set-name 1086940 "Baldur's Gate 3 [shelfmark test]" --dry-run   # prints old/new name and hashes, writes nothing
$B set-name 1086940 "Baldur's Gate 3 [shelfmark test]"             # prints the backup path
$B name 1086940          # Baldur's Gate 3 [shelfmark test]
$B header 1086940        # text hash "(= recomputed)", binary hash "(= SHA-1 of blob)"
$B verify                # binary still N/N
```

## 4. What Steam shows
Start Steam. Check and write down:
- [ ] library sidebar: does BG3 show the new name?
- [ ] BG3's game page header
- [ ] library search for `shelfmark`
- [ ] where the list sorts it (it has no `sortas`, so it should sort by the new name)

## 5. Does the edit survive Steam's own rewrite?
Quit Steam (it rewrites appinfo.vdf on quit), then:
```sh
$B name 1086940
$B header 1086940
```
| Result | Meaning |
|---|---|
| new name, same changeNumber, our text hash | Steam kept our entry: option 1 works |
| original name, **same** changeNumber, original text hash `8951555c…` | Steam threw out our entry, probably because of a hash check |
| original name, **newer** changeNumber/lastUpdated | the app got a real update from Valve; this is the expected "reapply" case for milestone 3 |

## 6. Second launch
Start Steam again, open BG3's store page and game page (this may make Steam refresh its data), quit, and run step 5 again.

## 7. Restore
With Steam quit:
```sh
$B remove 1086940 --name     # restores the recorded original and forgets the saved edit
# or, to get back the exact bytes:
cp ~/appinfo.vdf.manual-baseline "$F"
```
If Steam ever misbehaves: quit it and copy back the baseline or the `.bak-*` file next to `$F`.
Deleting `appinfo.vdf` also works; Steam downloads it again on next launch.

Send me the output of steps 3 and 5, and what you saw in step 4.
