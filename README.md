<h1 align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/images/wordmark-dark.png">
    <img src="docs/images/wordmark-light.png" alt="Shelfmark" width="450">
  </picture>
</h1>

**Give the games in your Steam library the names and sort order you want, on your Mac.**

Shelfmark is a small macOS app that renames games in Steam's library and changes
where they sort, without touching the games or your Steam account. Shorten
*The Elder Scrolls V: Skyrim* to *Skyrim*, file it under S instead of T, put a
series in release order, or move a game you never play to the bottom.

![Shelfmark's window: a table of games with Name, Sort As, Status, App ID and Type columns; Baldur's Gate 3 has Sort As "ZZZ" and is listed last](docs/images/screenshot.png)

*Baldur's Gate 3 sorts as "ZZZ", so it moves to the bottom of the library while keeping its name.*

- **Rename** any game: click its name and type.
- **Sort as**: Steam sorts the library by this instead of the name, so the name
  stays as it is but the game moves where you want it.
- **Works while Steam is open**: edits made while Steam runs wait and go in
  automatically when you quit Steam.
- **Undo any time**: restore Steam's original name and sort order for one game,
  several, or all of them.
- **Safe**: Steam's library file is backed up before every change, and nothing is
  ever written while Steam is running.

Shelfmark is free and open source (GPL-3.0). It is not affiliated with Valve or Steam.

## Download

Needs macOS 14 (Sonoma) or later, on Apple Silicon or Intel.

1. Download **`Shelfmark-x.y.z.dmg`** from the
   [latest release](https://github.com/metetolga/steam-shelfmark/releases/latest),
   open it, and drag **Shelfmark** onto the Applications folder next to it.
   (`Shelfmark-x.y.z.zip` holds the same app, if you prefer a zip.)
2. Open it. The first time, macOS refuses: *"Shelfmark" Not Opened. Apple could
   not verify "Shelfmark" is free of malware…* Click **Done**.
3. Open **System Settings → Privacy & Security**, scroll down to *"Shelfmark" was
   blocked to protect your Mac*, click **Open Anyway**, confirm with your
   password, then **Open Anyway** once more.

That's needed once; after that it opens normally. (Terminal alternative:
`xattr -dr com.apple.quarantine /Applications/Shelfmark.app`.)

Why the warning: apps from outside the App Store open without it only if
they're signed with a paid Apple Developer ID and checked by Apple. Shelfmark
isn't, yet. It's open source, so you can read the code or
[build it yourself](#build-the-app-yourself).

## How to use it

1. **Open Shelfmark.** It shows the games in your Steam library. Search by name
   or app ID at the top right.
2. **Rename:** click a game's name, type the new one, press Return (or click
   somewhere else). Escape cancels.
3. **Change where it sorts:** click its **Sort As** cell and type what Steam
   should sort it by, for example `Skyrim` or `Elder Scrolls 5`. Empty means
   "sort by the name".
4. **See your changes:** switch to **Edited** at the top. The Status column says
   where each edit is:
   - **Edited**: it's in your Steam library.
   - **Waiting for Steam to quit**: saved; it goes in when Steam quits.
   - **Replaced by Steam**: Steam overwrote it (usually after an update to that
     game); it goes back in when Steam quits, or with **Apply Now** (the
     toolbar button next to ↺) while Steam is closed.
5. **Undo:** select one or more games (⌘-click or ⇧-click) and click
   **↺ Restore Original** in the toolbar, or right-click → Restore Original.
   **Edit → Restore All Originals…** undoes every edit. Typing the original
   name back, or clearing Sort As, also undoes that edit.

### Steam open or closed?

Steam keeps its library in memory and rewrites the file when it quits, so a
change written while it runs would be lost. Shelfmark handles this for you:

- **Steam closed:** edits go into the library right away; start Steam to see them.
- **Steam open:** edits are saved and marked *Waiting for Steam to quit*. When you
  quit Steam, Shelfmark waits for it to finish writing, then puts them in. You'll
  see them the next time Steam starts.

If Shelfmark wasn't open when Steam quit, it applies the waiting edits the next
time you open it (with Steam closed).

### Good to know

- **Only on this Mac.** The names live in Steam's local files, not your Steam
  account: other computers, the Steam website and your friends still see the
  real names.
- **Steam updates can undo a rename.** When Steam refreshes a game's info (an
  update, for example), it may put the original name back. Shelfmark remembers
  your edits and puts them back the next time Steam quits while Shelfmark is
  open, or the next time you open Shelfmark with Steam closed.
- **"Games" means games you've opened in Steam's library.** Steam's files don't
  list which games you own, and its cache holds many you don't. A game shows up
  in Shelfmark once you've clicked it in Steam's library at least once. Games
  you edited are always shown.
- **What it touches.** Shelfmark changes only names and sort order in Steam's
  local cache file (`appinfo.vdf`). It doesn't change games, saves, artwork or
  your account, and it doesn't go online.

### Removing Shelfmark

1. With Steam closed, open Shelfmark and choose **Edit → Restore All Originals…**
   (or leave your edits in: Steam will replace them over time as it refreshes
   games).
2. Drag Shelfmark from Applications to the Trash.
3. Optionally delete `~/Library/Application Support/steam-shelfmark/` (your
   saved edits and backups of Steam's file).

## Command-line tool (`steam-shelfmark`)

Everything the app does is also available in the Terminal, through the same
saved edits. The app and the command-line tool can be used side by side.

```sh
brew install metetolga/tap/steam-shelfmark
```

Then `steam-shelfmark --help` or `man steam-shelfmark`.

Quit Steam first, or use `--save-only` (below): Steam rewrites appinfo.vdf when
it quits, so anything written while it runs would be lost. The tool refuses to
write while Steam is running.

```sh
B=steam-shelfmark                                 # or ./build/steam-shelfmark from a build
$B list --games "baldur"                          # find the app id (games and demos only)
$B set-name 1086940 "Baldur's Gate 3 (custom)"    # saved, then applied
$B set-sortas 1086940 "ZZZ Baldur's Gate 3"       # sort order, name unchanged
$B list-overrides                                 # saved edits; are they still in effect?
$B apply                                          # put them back after Steam overwrote them
$B remove 1086940 --sortas                        # restore the original, forget the edit
$B remove 1086940                                 # ...or both fields
$B set-name 1086940 "BG3" --save-only             # Steam running: save now, apply later
$B apply --when-steam-quits                       # ...waits for you to quit Steam, then applies
```

Every write command takes `--dry-run`. Edits are saved in
`~/Library/Application Support/steam-shelfmark/overrides.json` (`--overrides` to
use another file); `-f` picks another appinfo.vdf.

Before each write appinfo.vdf is backed up to
`~/Library/Application Support/steam-shelfmark/backups/` (the newest 10 are
kept; `steam-shelfmark backups` lists them and shows how to restore one), then
the new file is written to a temp file, read back and checked, and renamed into place.

Inspecting: `list`, `name`, `dump <appid>`, `info`; diagnostics: `header <appid>`,
`verify`, `hashtext <appid>`, `roundtrip`.

---

## For developers

A C++20 core reads and writes Steam's binary `appcache/appinfo.vdf` (formats
v27–v29, byte-for-byte round trip) and keeps the user's edits in a JSON file.
The CLI and the macOS app are both front ends to the same library API
(`shelfmark::Session`); the app calls it from Swift through Swift's C++ interop.

### Layout

```
include/appinfo/, src/core/     core library: file format, binary KeyValues, SHA-1 (no dependencies)
include/shelfmark/io.hpp,       Steam process check, file lock, backup + atomic replace,
  src/io/                         the library-cache scan behind the app's Games filter
include/shelfmark/overrides.hpp, the saved-edits file (overrides.json) and applying/reverting
  apply.hpp, src/overrides/       edits (nlohmann/json, used only here)
include/shelfmark/session.hpp,  Session: the API the CLI and the app use (noexcept, result structs)
  src/session/
src/cli/                        the steam-shelfmark CLI; man/steam-shelfmark.1 is its man page
Package.swift, macos/           Shelfmark: ShelfmarkKit (Swift wrapper + app logic, tested),
                                  the SwiftUI app, make_app.sh, icon drawn in code
tests/                          synthetic v27/v28/v29 files built in code; round trip, overrides,
                                  apply, session, and the CLI end to end (cli_test.sh)
docs/                           manual tests against a real Steam; maintenance.md
```

### Build and test

Requires CMake 3.20+, a C++20 compiler and nlohmann/json (`brew install nlohmann-json`).

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build
cmake --install build --prefix ~/.local   # optional: bin/steam-shelfmark + man page
```

`-DBUILD_TESTING=OFF` skips building the tests; `-DSHELFMARK_SANITIZE=ON` builds
with AddressSanitizer and UndefinedBehaviorSanitizer. `man ./man/steam-shelfmark.1`
shows the man page from the repo.

The Swift side (needs Xcode, not only the Command Line Tools):

```sh
swift build && swift test
```

### Build the app yourself

From the repo root (needs Xcode and `brew install nlohmann-json`):

```sh
macos/make_app.sh        # dist/Shelfmark.app, Shelfmark-x.y.z.zip and .dmg (universal, ad-hoc signed)
swift run Shelfmark      # or run it straight from the source
# on a copy instead of Steam's own file:
swift run Shelfmark -appinfo /path/to/appinfo.vdf -overrides /path/to/overrides.json
```

### CI and formatting

GitHub Actions builds and tests on every push and pull request, and monthly:
a Release build, a Debug build with sanitizers, and the Swift package, which
also builds Shelfmark.app and uploads it as an artifact. C++ is formatted with
clang-format 18.1.8 and Swift with swift-format; CI fails on unformatted code.
What to check after a Steam update or a new macOS: `docs/maintenance.md`.

### Roadmap

Done:
1. **Parser + round trip**: confirmed on a real v29 file.
2. **Rename**: `set-name` and `set-sortas`, both checked in Steam.
3. **Saved edits**: `overrides.json`, `apply`, `list-overrides`, `remove`, checked in Steam.
4. **CLI polish + Homebrew formula**: `brew install metetolga/tap/steam-shelfmark`.
5. **macOS app**: Shelfmark, with edits that wait for Steam to quit; downloadable
   from the Releases page.

Next:
- The command-line tool on Linux and Windows (the app stays macOS-only).
- 1.0.

## License

GPL-3.0-or-later. See `LICENSE`.

## Acknowledgements

Built with [nlohmann/json](https://github.com/nlohmann/json) by Niels Lohmann
(MIT License). Its license is included in Shelfmark.app (Shelfmark → About Shelfmark).
