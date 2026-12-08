# Manual test: installing Shelfmark.app from a download (milestone 5, step 7)

What this answers, which only a real download can:
1. Does a downloaded (quarantined) copy open after the README's "Open Anyway" steps,
   and are the README's words right for your macOS version?
2. Does the bundled app (not `swift run`) work against your real Steam, with no
   permission prompts?

## 1. Download it like a user would
CI builds the app on every push. In your browser (so macOS marks the file as downloaded):
GitHub → steam-shelfmark → **Actions** → the latest run on `main` → **Artifacts** →
**Shelfmark-app**. That downloads a zip containing `Shelfmark-0.6.0.zip`; open both,
then drag **Shelfmark** to Applications.

Check the quarantine mark is there (otherwise the test proves nothing):
```sh
xattr -p com.apple.quarantine /Applications/Shelfmark.app
```
✅ Prints something like `0083;…;Safari;…` (or your browser's name).

## 2. First launch
Double-click Shelfmark in Applications.
✅ macOS refuses to open it. **Write down the exact dialog text and buttons.** Click **Done**.

System Settings → Privacy & Security → scroll down.
✅ A line about Shelfmark being blocked, with **Open Anyway**. Click it, confirm (password or
Touch ID), and open it.
✅ Shelfmark opens. Quit it and open it again from Applications: no warning this time.

Compare with the README's "Install" section and tell me what differs.

## 3. The app on your real Steam (Steam quit)
✅ No permission prompt (Files and Folders, Full Disk Access, …) appears.
✅ **Games** shows your games; **Shelfmark → About Shelfmark** says version 0.6.0.
Give one game a sort-as, then select it and click ↺. ✅ Written, then restored.

## Clean up
To remove it: drag Shelfmark from Applications to the Trash. Your saved edits stay in
`~/Library/Application Support/steam-shelfmark/`.

# Fix in 0.6.1: Steam quitting wasn't noticed

In 0.6.0, an edit saved while Steam ran stayed "Waiting for Steam to quit" after Steam quit:
quitting Steam brings Shelfmark's window forward, and that refresh hid the quit from the
apply logic. Install the newest **Shelfmark-app** artifact (replace the old app; Open Anyway
may be needed once more), then:

1. Start Shelfmark (Steam quit). If BG3's "ZZZ" sort-as from 0.6.0 is still waiting, it's
   applied now: ✅ "Applied 1 edit to Steam's library." Then restore it (select, ↺).
2. In a Terminal, watch what the app sees:
   ```sh
   log stream --level info --predicate 'subsystem == "io.github.metetolga.steam-shelfmark"'
   ```
3. Start Steam. ✅ The log shows `Steam started`. In Shelfmark, give BG3 the sort-as `ZZZ`:
   ✅ "Waiting for Steam to quit".
4. Quit Steam, and don't touch anything. ✅ Within a few seconds the log shows `Steam quit`,
   `… edits waiting: applying` and `apply: 1 applied …`; Shelfmark shows "Applied 1 edit".
5. Start Steam. ✅ BG3 is at the bottom of the library.
6. Repeat 3–5, but this time click on Shelfmark's window while Steam is quitting. ✅ Same result.

Send back the log lines from step 4 if anything differs.
