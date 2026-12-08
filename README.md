<img src="docs/images/icon.png" alt="" width="128" align="right">

# steam-shelfmark

Rename games in your Steam library, locally. A small C++ core reads and writes
Steam's `appcache/appinfo.vdf`; a CLI sits on top, and so does a native macOS
app, Shelfmark.

Changes are local only, and Steam overwrites them when it refreshes app info,
so the plan is to keep your renames in a file and reapply them.

## Layout

```
include/appinfo/   public API: appinfo.hpp (file format), kv.hpp (binary KeyValues), sha1.hpp
src/core/          library implementation; bytes.hpp is internal
src/cli/           `steam-shelfmark` command-line tool
tests/             synthetic v27/v28/v29 files, parse + byte-identical round-trip
macos/             Shelfmark, the SwiftUI app (ShelfmarkKit: Swift wrapper + app logic; make_app.sh)
```

## Install

```sh
brew install metetolga/tap/steam-shelfmark
```

Then `steam-shelfmark --help` or `man steam-shelfmark`.

## Build

Requires CMake 3.20+, a C++20 compiler and nlohmann/json (`brew install nlohmann-json`).

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build
cmake --install build --prefix ~/.local   # optional: bin/steam-shelfmark + man page
```

`-DBUILD_TESTING=OFF` skips building the tests. The macOS app's Swift side
builds with `swift build && swift test` (needs Xcode, not only the Command Line Tools). `man steam-shelfmark` (or
`man ./man/steam-shelfmark.1` from the repo) documents every command.

## Use

Quit Steam first: Steam rewrites appinfo.vdf when it quits, so anything written
while it runs is lost. The tool refuses to write while Steam is running.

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

Inspecting: `info`, `dump <appid>`, `header <appid>`, `verify`, `roundtrip`.

## The macOS app (Shelfmark)

Needs macOS 14 or later (Apple Silicon or Intel). Shelfmark is not affiliated
with Valve or Steam.

### Install

1. Download `Shelfmark-x.y.z.dmg` from the
   [Releases page](https://github.com/metetolga/steam-shelfmark/releases/latest),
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
they're signed with a paid Apple Developer ID and notarized by Apple.
Shelfmark is signed ad hoc instead. It's open source, so you can read the code
or build it yourself (below).

### Build it yourself

From the repo root (needs Xcode, not just the Command Line Tools, and
`brew install nlohmann-json`):

```sh
macos/make_app.sh        # dist/Shelfmark.app, Shelfmark-x.y.z.zip and .dmg
swift run Shelfmark      # or run it straight from the source
# on a copy instead of Steam's own file:
swift run Shelfmark -appinfo /path/to/appinfo.vdf -overrides /path/to/overrides.json
```

### Using it

A table of your games (or only the ones you edited), with search. "Your games"
are the ones whose page you've opened in Steam's library: Steam's files don't
say which games you own, and its cache holds many you don't. Click a name or
sort-as to edit it; Return or clicking away saves. An empty sort-as, or typing
the original back, drops the edit. To undo edits, select games (⌘/⇧-click) and
click ↺ (or right-click → Restore Original); Edit → Restore All Originals…
undoes everything. While Steam runs, edits are saved and marked
"Waiting for Steam to quit"; when Steam quits, the app waits for it to finish
writing its file and applies them. Edits that were still waiting when the app
was closed are applied the next time it starts with Steam not running. It uses
the same saved-edits file as the CLI.

## Roadmap

1. **Parser + round-trip**: confirmed on a real v29 file.
2. **Rename**: `set-name` and `set-sortas`, both checked in Steam.
3. **Saved edits**: `overrides.json`, `apply`, `list-overrides`, `remove`, checked in Steam.
4. **CLI polish + Homebrew formula**: v0.1.0, `brew install metetolga/tap/steam-shelfmark`.
5. **macOS app**: Shelfmark, built by `macos/make_app.sh` (universal, ad-hoc
   signed); CI uploads it as an artifact on every push.

## License

GPL-3.0-or-later. See `LICENSE`.
