# Manual test: `set-sortas` on Baldur's Gate 3 (app 1086940)

> Since milestone 3, `set-name` and `set-sortas` also save the edit to
> `~/Library/Application Support/steam-shelfmark/overrides.json`; undo with `remove`.

What this answers:
1. Does Steam accept a key we **added to the string table**? Your file has no `sortas`
   anywhere, so the first `set-sortas` appends it (1646 → 1647 keys).
2. Does the macOS library actually **sort by** `sortas`?
3. Do both survive Steam rewriting the file when it quits?

Run every command from the repo root, after `cmake --build build`.

```sh
B=./build/steam-shelfmark
F="$HOME/Library/Application Support/Steam/appcache/appinfo.vdf"
```

## 0. Safety copy
Quit Steam completely (**Steam → Quit Steam**), then:
```sh
pgrep -x steam_osx || echo "Steam is not running"
cp "$F" ~/appinfo.vdf.sortas-baseline
```

## 1. Baseline
```sh
$B info                               # note the string table count (1646 when last checked)
$B dump 1086940 | grep sortas         # prints nothing: no sortas yet
```
Also note where Baldur's Gate 3 currently sits in the library's alphabetical list.

## 2. Set it
```sh
$B set-sortas 1086940 "AAA Baldur's Gate 3" --dry-run
$B set-sortas 1086940 "AAA Baldur's Gate 3"
```
Expected output includes:
`sortas: <none> -> "AAA Baldur's Gate 3"` and
`string table: 1646 -> 1647 keys (appended: "sortas")`, plus a backup path.
```sh
$B dump 1086940 | grep sortas         # "sortas"  "AAA Baldur's Gate 3"
$B header 1086940                     # both hashes "(= ...)"
$B verify                             # binary N/N
```

## 3. What Steam shows
Start Steam. In the library (sorted alphabetically):
- [ ] does BG3 move to the top of the list?
- [ ] is the displayed name still "Baldur's Gate 3"? (`sortas` should only change the order)
- [ ] does searching "baldur" still find it?
- [ ] open BG3's game page and store page (this may make Steam refresh its data)

## 4. Does it survive Steam's rewrite?
Quit Steam, then:
```sh
$B info                               # string table: still 1647? (Steam may drop or keep "sortas")
$B dump 1086940 | grep sortas         # still there?
$B header 1086940
```
| Result | Meaning |
|---|---|
| sortas present, table 1647, BG3 sorted first | Steam accepts the added key: `set-sortas` works |
| sortas gone, changeNumber same | Steam threw out our entry or the key; tell me |
| sortas gone, changeNumber newer | a real update from Valve came in; the expected "reapply" case for milestone 3 |
| Steam won't start, or the library is empty/broken | restore immediately (step 6) and send me the output from step 2 |

## 5. Second launch
Start Steam once more, check the sort order again, quit, and run step 4 again.

## 6. Restore
With Steam quit:
```sh
$B remove 1086940 --sortas   # restores the original (no sortas) and forgets the saved edit
# the "sortas" key stays in the string table; that's harmless.
# To get back the exact original bytes instead:
cp ~/appinfo.vdf.sortas-baseline "$F"
```

Send me the output of steps 2 and 4, and what you saw in step 3.
