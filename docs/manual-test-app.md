# Manual test: the Shelfmark app (milestone 5, step 6)

What this answers, which only a real Steam can:
1. Does the app notice Steam starting and quitting (it looks at the process list
   whenever any app launches or quits, and every 5 s)?
2. Does an edit made while Steam runs go in automatically when Steam quits, and does
   Steam keep it?
3. Does a restore queued while Steam runs, with the app closed before Steam quits, get
   applied the next time the app starts?

Run from the repo root. The first `swift run` compiles everything (a minute or two).

```sh
B=./build/steam-shelfmark
F="$HOME/Library/Application Support/Steam/appcache/appinfo.vdf"
cp "$F" ~/appinfo.vdf.before-app     # your own safety copy
```

## 1. Look around (Steam quit)
Quit Steam, then:
```sh
swift run Shelfmark
```
✅ A "Shelfmark" window (and Dock icon) with your games and demos, sorted the way Steam
sorts them (by sort-as, else name). No "Steam is running" bar.
✅ BG3 shows "Edited" (the "[saved]" name from the earlier tests). Hover over "Edited":
the tooltip shows the original name.
✅ "All" shows ~213 rows including tools; "Edited" shows only BG3; search "baldur" and
"1086940" both find it.

## 2. Edit with Steam quit
Back on "Games": click BG3's **Sort As** cell, type `ZZZ Baldur's Gate 3`, press Return.
✅ Status stays "Edited", no message bar; BG3 moves to the bottom of the table.
```sh
$B list-overrides
```
✅ `1086940 (…): active` with `sortas: "ZZZ Baldur's Gate 3"`.

## 3. Start Steam (keep the app open)
✅ Within ~5 s the app shows "Steam is running. Edits are saved now and go into your
library when Steam quits." The **Apply Now** button (toolbar) is greyed out.
✅ In Steam, BG3 is at the bottom of the library.

## 4. Rename while Steam runs
In the app, click BG3's **Name**, type `BG3`, press Return.
✅ A message "Saved. Steam is running, so this goes into your library when Steam quits."
✅ The cell keeps showing `BG3`; Status "Waiting for Steam to quit" (hover: Steam still
shows the old name); footer "… · 1 waiting for Steam to quit".
Also try: click the name, type something, press **Escape**: the old value comes back and
nothing is saved.

## 5. Quit Steam (keep the app open)
Steam > Quit Steam.
✅ Within a few seconds: briefly "Steam quit. Waiting for it to finish writing its
library…", then "Applied 1 edit to Steam's library."; Status back to "Edited".
Write down roughly how long it took after Steam's window closed.

## 6. Start Steam again
✅ BG3 is called **BG3** and is at the bottom. Then leave Steam running.

## 7. Restore while Steam runs, with the app closed before Steam quits
In the app: right-click BG3 → **Restore Original**.
✅ Status "Restoring when Steam quits"; name cell shows "Baldur's Gate 3".
Now quit the **app** first (⌘Q), then quit Steam, then:
```sh
$B list-overrides       # still lists 1086940, with the restore pending
swift run Shelfmark
```
✅ The app opens with "Applied 1 edit to Steam's library."; BG3 has no status, its
name is "Baldur's Gate 3" and its sort-as is empty.
```sh
$B list-overrides       # no saved edits
```
✅ Start Steam: BG3 has its real name and is back in its usual place.

## If something goes wrong
Quit Steam, then `cp ~/appinfo.vdf.before-app "$F"` restores the file; the app's backups
are in `~/Library/Application Support/steam-shelfmark/backups/` (`$B backups`).

Send back: which ✅ didn't hold, and the time in step 5.

# Part 2 (0.5.3): the Games filter and restoring several games

Steam quit, then `swift run Shelfmark`.

1. ✅ The filter has two segments, **Games** and **Edited**. Games shows your library: BG3,
   Elden Ring, Skyrim SE, Deadlock, Warframe (its page was opened) and nothing you don't own.
   Hover over the segments: the tooltip explains "opened its page in Steam's library".
2. Give two games a sort-as (e.g. Elden Ring `ZZZ 1`, Deadlock `ZZZ 2`), then ⌘-click both rows.
   ✅ The ↺ toolbar button is enabled; its tooltip says "Restore the originals of the 2 selected games".
3. Click ↺. ✅ A dialog "Restore the originals of 2 games?"; **Cancel** changes nothing.
   Click ↺ again → **Restore**. ✅ Both sort-as cells are empty, no status.
   ```sh
   ls -t ~/Library/Application\ Support/steam-shelfmark/backups | head -3
   ```
   ✅ Only **one** new backup for the two games.
4. Give one game a sort-as, right-click it → **Restore Original**. ✅ Restored at once, no dialog.
5. With Steam quit, give Elden Ring a sort-as `ZZZ 1` (written now). Start Steam, then give
   Deadlock a sort-as `ZZZ 2` (saved, waiting for Steam to quit).
   **Edit → Restore All Originals…** → ✅ dialog for 2 (or more, if others are still edited) → Restore.
   ✅ Deadlock loses its status at once (its edit never reached Steam's file, so it's just dropped);
   Elden Ring shows "Restoring when Steam quits".
   Quit Steam. ✅ "Applied 1 edit to Steam's library."; the Edited segment is empty.
