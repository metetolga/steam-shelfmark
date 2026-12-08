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
