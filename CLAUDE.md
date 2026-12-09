# steam-shelfmark

Rename games (`common/name`, `common/sortas`) in Steam's local `appinfo.vdf` on macOS.
GPL-3.0. Scope is names only: no artwork, launch options or other metadata.

## Build & test
Needs nlohmann/json (`brew install nlohmann-json`); it's the only dependency.
```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build
ctest --test-dir build --output-on-failure
# with ASan + UBSan, as in CI:
cmake -S . -B build-asan -DSHELFMARK_SANITIZE=ON && cmake --build build-asan && ctest --test-dir build-asan
```
Swift side (the macOS app), from the repo root; needs Xcode selected (`xcode-select -p`), not just the Command Line Tools, which lack the `CxxStdlib` overlay:
```sh
swift build && swift test
```
CI: `.github/workflows/ci.yml` (macOS; Release, Debug+sanitizers, and the Swift package) on every push to main, every PR, monthly (1st, 06:00 UTC) and by hand. Runners are pinned (`macos-26`, `ubuntu-26.04`), not `-latest`: move them each September with the new macOS/Xcode. Dependabot (`.github/dependabot.yml`) opens one grouped PR a month for the Actions. What to do when: `docs/maintenance.md`.
Version: the `VERSION` file (CMake reads it; `cli_test.sh` checks `--version` matches).

Formatting (CI fails otherwise): C++ with **clang-format 18.1.8** exactly (`.clang-format`; `pipx install clang-format==18.1.8`), Swift with Xcode's swift-format (`.swift-format`):
```sh
git ls-files -z '*.cpp' '*.hpp' | xargs -0 clang-format -i
swift format --in-place --recursive macos Package.swift
```
Formatting-only commits go into `.git-blame-ignore-revs`. swift-format comes with Xcode, so CI's version can differ from yours (2026-12-08: CI 6.3.0, local 6.4.4; both agreed). If CI's lint flags code that passes locally, that's the cause: format to what CI wants.

## Layout
- `include/appinfo/`, `src/core/`: C++20 core library `appinfo` (no platform code except `defaultAppInfoPath`)
- `include/shelfmark/io.hpp`, `src/io/`: `shelfmark_io` library: Steam process check (macOS libproc) and `safeReplace` (backup, temp file, validate, rename)
- `include/shelfmark/{overrides,apply}.hpp`, `src/overrides/`: `shelfmark_overrides` library: the saved-edits JSON file (nlohmann/json, linked PRIVATE), and `applyOverrides` / `revertOverride` (pure, no file I/O)
- `include/shelfmark/session.hpp`, `src/session/`: `shelfmark_session`, the library API front ends use (CLI now, the macOS app later): `Session` loads appinfo.vdf, and set/apply/remove/list return result structs. Every public function is `noexcept` and reports a `Status` (Swift can't catch C++ exceptions); no method Swift needs may return a reference into the object (Swift doesn't import those).
- `src/cli/main.cpp` (the `kCommands` table drives parsing, argument checks and help; read-only commands), `src/cli/edit.cpp` (set-name, set-sortas, apply, list-overrides, remove, backups: only formats Session results): the `steam-shelfmark` CLI
- `man/steam-shelfmark.1`: the man page (mdoc, hand-written; `mandoc -Tlint` must be clean). `cli_test.sh` checks it documents every command, so a new command needs an `.It Cm` entry.
- `docs/manual-test-*.md`: manual tests against the real Steam (BG3, 1086940)
- `docs/maintenance.md`: the maintenance checklists (after a Steam update, every September, Dependabot, bug reports)
- `tests/`: synthetic files only, built in code (`fixtures.hpp`; `makeMixedFile` / `make_fixture <out> 29 mixed` has typed apps); shared helpers in `check.hpp`; `cli_test.sh` runs the real binary on `make_fixture` output with HOME in a temp dir
- `Package.swift` (repo root): target `ShelfmarkCxx` compiles our C++ sources for Swift; `macos/Sources/ShelfmarkKit` wraps `Session` in Swift types (`Library.swift`) and holds the app's logic (`LibraryModel.swift`, @MainActor @Observable: filter/search, write mode, apply at launch and when Steam quits); `macos/Sources/Shelfmark` is the SwiftUI app (views + `SteamWatcher` only, no logic worth testing); `macos/Tests/` (Swift Testing, embedded fixtures; model tests fake Steam with `steamCheck:`). Swift interop: `import CxxStdlib` for std::string/std::vector conversions.
- App bundle: `macos/make_app.sh [out]` → `dist/Shelfmark.app` + `dist/Shelfmark-<VERSION>.zip` + `.dmg` (app + Applications link; universal arm64+x86_64, release build, Info.plist from `macos/Info.plist.in`, ad-hoc signed, zipped with ditto). Not notarized (no Developer ID): Gatekeeper rejects it until the user clicks Open Anyway (README). CI's Swift job builds it, checks archs/version/bundle id/signature, and uploads the .dmg and .zip as artifact `Shelfmark-app`. `dist/` is gitignored.
- App icon: drawn in code by `macos/icon/draw_icon.swift` (approved by the user 2026-12-08: navy books, a grey book leaning right with a diagonal piston arm on its spine, steel-blue background, walnut shelf). `make_app.sh` renders it at 1024 px, scales to every size with sips and packs `AppIcon.icns` with iconutil (`CFBundleIconFile`). `docs/images/icon.png` (256 px, shown in the README) is rendered from the same script; regenerate it when the icon changes. `docs/images/wordmark-{light,dark}.png` (the README's header: "Shelfmark" left, icon right, transparent; dark text for GitHub's light theme and light text for its dark theme, picked by a `<picture>`) come from `macos/icon/draw_wordmark.swift <icon.png> <out.png> light|dark`; regenerate both when the icon changes. `docs/images/social-preview.png` (1280×640, GitHub's social preview) comes from `macos/icon/draw_social_preview.swift <icon.png> <out.png>`; the user uploads it by hand (repo Settings > General > Social preview; no API). The user's Mac uses the Clear (dark) icon style, so icons show greyscale there; that's macOS, not the icon.
- README: user-facing first (what Shelfmark is, `docs/images/screenshot.png` (the user's own screenshot of the app, 1800×944), download, how to use, the CLI), then "For developers" (layout, build, CI, roadmap). Keep the user part free of build details; update the screenshot when the window changes noticeably.
- Running the app: `swift run Shelfmark`; `-appinfo <path> -overrides <path>` (UserDefaults argument domain) points it at a copy.

## Rules
- Tests never touch `~/Library/Application Support/Steam`. Manual checks on real data use a copy in a scratch dir.
- Never write Steam's file while Steam is running (process `steam_osx`). Back up with a timestamp, write a temp file in the same dir, re-parse it, then rename.
- Backups: Steam's own appinfo.vdf -> `~/Library/Application Support/steam-shelfmark/backups/`; a `-f` file -> next to itself (never mixed). Newest 10 kept, pruned only after a successful write.
- Dependencies: only nlohmann/json, and only in `shelfmark_overrides`. It's MIT and header-only, so it's compiled into every binary: anything we distribute as a binary must carry its notice. Shelfmark.app does (`macos/Credits.rtf`, shown in About Shelfmark; CI checks it); prebuilt CLI binaries (e.g. for Linux/Windows) will need a copy of its license next to them. The `appinfo` core stays dependency-free. One commit per reviewable step; each step builds and passes ctest.
- Locking: every write (setField/applyAll/remove) takes an exclusive flock on `<overrides dir>/.lock` (wait up to `Paths::lockTimeoutMs`, default 5 s, then `ErrorCode::Busy`), then re-reads appinfo.vdf if it changed on disk, so a long-lived session (the app) never writes a stale copy over another process's (or Steam's) changes. Dry runs don't lock.
- Apply on Steam quit: `Session::waitForSteamToQuit(timeoutMs, quietMs)` waits for the Steam process to exit, then until appinfo.vdf's size and mtime are unchanged for `quietMs` (default 1 s). CLI: `apply --when-steam-quits`. Testing hook: `SHELFMARK_STEAM_PROCESS_NAME` makes `isSteamRunning()` look for another process; `cli_test.sh` plays Steam with a copy of `tests/fake_process` (a copy of /bin/sleep can't be used: macOS kills relocated system binaries). Confirmed against the real Steam (see below).
- Pending edits (format v2): `WriteMode::SaveOnly` writes only overrides.json, marking the app `"pending": true`; `remove` with SaveOnly queues `"restore": [...]` if the file still has our value. `applyOverrides` carries out restores first, then edits, and clears `pending`. SaveOnly never touches appinfo.vdf, so it skips the Steam-running check. Version-1/2 files are read and written back as v3.
- Our own earlier values (format v3, `"replaces"`): changing a field we already edited leaves our earlier value in appinfo.vdf until applied. `applyOverrides`' original-tracking would take it for a Valve change and record it as the original (bug found in the app's manual test, 2026-12-08: sortas "ZZZ " then "ZZZ Baldur's Gate 3" recorded "ZZZ " as original). So `setField` notes the earlier value in `replacesName`/`replacesSortas` (only while pending; cleared on apply), and `isOurs()` (apply, revert, remove) counts it as ours.
- Write order: set/apply save overrides.json first, then appinfo.vdf; remove writes appinfo.vdf first. A failure in between then leaves the saved edits describing at least what's in appinfo.vdf.
- CLI exit status: 0 ok, 1 error, 2 wrong usage (`UsageError`). New commands go into `kCommands`; `cli_test.sh` checks each has a help page.
- License GPL-3.0-or-later; every source file starts with `// SPDX-License-Identifier: GPL-3.0-or-later`.
- Stage files by name after `git status`; never `git add -A` (a real appinfo.vdf got committed that way once). `*.vdf` is gitignored.
- No Claude attribution (Co-Authored-By etc.) in commits or PRs.
- Everything user-facing is named `steam-shelfmark`: CMake project, CLI binary, and the
  data folder `~/Library/Application Support/steam-shelfmark/`. Internal namespace: `shelfmark`.
- The macOS app's display name is **Shelfmark** (no "Steam" in the app name: trademark). Bundle id `io.github.metetolga.steam-shelfmark`.
- App editing rules (`LibraryModel`): the table shows `effectiveName`/`effectiveSortAs` (what Steam will have once saved edits are applied), so a pending edit doesn't snap back. Empty name: ignored. Empty sort-as, or typing the recorded original: drops that field's edit (restore). Writes use SaveOnly while Steam runs; a `.steamRunning` error from a race retries as SaveOnly.
- Performance: loops over all apps must read from the `AppEntry` directly; `AppInfoFile::find` and `commonString(file, id, …)` are linear searches (fine for one app). Measured 2026-12-08 on a generated 50k-app / 71 MB file: `games()` 13 ms, open 0.2 s, one write 0.7 s. Swift `Library` is a final class (a struct copied the whole session on each write).
- Follow-ups noted, not done (2026-12-08 review): (1) the app writes on the main thread, so a write freezes the window for its duration (4 ms on a 213-app file, ~0.7 s at 50k apps, plus up to 5 s if the CLI holds the lock); move writes off the main thread if big libraries matter. (2) Saved-edits format idea for before 1.0: per field store wanted / original / last-written; "pending" = wanted ≠ last written and "ours" = equals either, replacing `pending` + `replaces` (`restore` stays). Not done now: v3 is correct and tested, and it would be another migration.
- KeyValues limits: parsing stops at 64 nested objects (real entries: max 6). Text hash: string, int32 and 64-bit ints are printed as decimal; float as "%f" (a guess, kept because the synthetic test files and the Homebrew formula's embedded file contain a float, and Steam doesn't appear to check the text hash); wide string, pointer and color are refused with a clear error (none occur in real files).
- Versioning: each milestone-5 step ends with a version bump (0.1.1 library API, 0.1.2 locking, 0.2.0 pending edits, 0.3.0 game/demo type filter, 0.4.0 apply on Steam quit, 0.5.0 app, 0.6.0 app build).
- Game filter: `isGameType()` = common/type "game" or "demo", any case (the real file has both "Game" and "game"). appinfo.vdf is a cache of every app the client fetched info for (store pages visited, Valve's apps, demos), not a list of owned games, and nothing local lists owned games in readable form (licensecache is encrypted and undocumented: don't go there). So the app's **Games** filter (decided 2026-12-08) = apps with a `userdata/*/config/librarycache/<appid>.json` (Steam writes one when the game's library page is first shown; confirmed with Warframe: added to the library, no file until its page was opened) plus anything edited; without that data (a copy, or nothing found) it falls back to `isGameType()`. Only the two filters Games / Edited: no "All" (the user: nobody needs to edit tools/configs). The CLI keeps `--games` (type filter).
- Restorable = an edited field not already queued for restore (`SavedEdit.hasRestorableField`), per field: a queued name restore must not block restoring a newer sort-as (bug found 2026-12-08 with Deadlock). The status shows "Restoring when Steam quits" only when every edited field is queued.
- Restoring several apps: `Session::removeMany` reverts them in one write and one backup (one backup each could push the pre-restore backup out of the newest 10). The app: multi-select, toolbar ↺ / context menu act on the selection (one app at once, several after a confirmation), Edit > Restore All Originals… (confirmation).
- Bumping isn't releasing; tags/formula/app downloads only when the user says so.

## Confirmed format facts (from the real file)
Only list facts checked against a real `appinfo.vdf` (checked 2026-12-07, Steam build 1794536281, macOS arm64).
- The macOS file is v29 (`0x07564429`), universe 1, with an i64 string-table offset after the header.
- The layout in `appinfo.hpp` parses the whole file: 213 apps, 1646 string-table keys, no trailing bytes.
- `serialize()` reproduces the file byte for byte.
- `binaryHash` == SHA-1 of the KV blob exactly as stored (v29: keys as u32 string-table indices). 213/213 match.
- Only KV types 0 (object), 1 (string) and 2 (int32) occur. No object repeats a key.
- `textHash` is **not** reliably reproducible: `textVdfForHash` (tralph3's format) matches 65/213.
  Signed vs unsigned int32 makes no difference, and neither does how empty objects are rendered. Entries with picsToken != 0 never match (0/44).
  Working theory (not confirmed): it's the SHA-1 of the text buffer the PICS server sent, which we don't have.
  `verify` reports it but doesn't fail on it.
  **Decision (option 1):** `set-name` recomputes textHash with `textVdfForHash`, like tralph3's editor.
  Confirmed by the user's manual test (2026-12-07): Steam shows the new name, keeps it
  through quit/relaunch and after opening the store page, and renaming it back works.
- `sortas` does not occur in the file at all (not in any app, not in the string table).
  `set-sortas` appends the key to the end of the string table so existing indices stay valid.
  Confirmed by the user's manual test (2026-12-07): string table went 1646 -> 1647, Steam
  accepted the added key, the library sorted BG3 by sortas ("ZZZ …" moved it to the bottom)
  while still showing its real name, and the sortas was still in the file afterwards.
- Types in the real file (2026-12-08): 121 tool, 52 config, 17 game, 13 dlc, 5 demo, 3 application (213 apps; type spelled in mixed case).
- Saved edits (milestone 3) confirmed by the user's manual test (2026-12-07, `docs/manual-test-apply.md`): set/apply/remove,
  overwrite detection and the Steam-running refusal all behave as designed against a real Steam.
- Apply on Steam quit confirmed by the user's manual test (2026-12-08, `docs/manual-test-when-steam-quits.md`): with Steam
  running, set-sortas is refused and `--save-only` saves it as pending; `apply --when-steam-quits` waited, applied after
  Steam quit, and Steam's next launch kept the edit (BG3 sorted to the bottom); `remove --sortas` restored the original.
- The downloaded app (0.6.1) confirmed by the user's manual test (2026-12-08, `docs/manual-test-app-download.md`): Open Anyway flow, edits saved while Steam runs are applied when it quits (also with Shelfmark's window clicked during the quit), kept on Steam's next launch.
- Steam's bundle id on macOS: `com.valvesoftware.steam` (`osascript -e 'id of app "Steam"'`). The app doesn't rely on it: the client process (steam_osx) is started by the Steam.app launcher, so `SteamWatcher` re-checks the process list on any app launch/quit, on activation and every 5 s. The model's `checkSteam()` applies whenever Steam isn't running and edits are waiting, once per time Steam was down (`appliedSinceSteamRan`, re-armed when Steam is seen running) — **not** only on a running → not-running change: that version missed quits in the downloaded app (2026-12-08), because quitting Steam brings Shelfmark's window forward and the activation's `refresh()` recorded "not running" first. While edits wait (or an apply runs) the model holds a `ProcessInfo.beginActivity` so App Nap can't delay the checks. Logging: `log stream --level info --predicate 'subsystem == "io.github.metetolga.steam-shelfmark"'`.

## Releasing
1. Bump `VERSION`; push; wait for CI to pass.
2. `git tag -a vx.y.z <commit> -m ...` on that commit; `git push origin vx.y.z`.
3. sha256 of `https://github.com/metetolga/steam-shelfmark/archive/refs/tags/vx.y.z.tar.gz`
   (download twice, compare). Update url + sha256 in `~/code/homebrew-tap/Formula/steam-shelfmark.rb`.
4. `brew install --build-from-source metetolga/tap/steam-shelfmark`, `brew test`,
   `brew audit --strict --online --formula metetolga/tap/steam-shelfmark`, `brew style`; then push the tap.
The formula's test embeds a `make_fixture ... 29` file as hex; regenerate it if the fixture changes.
App releases (when the user asks): run make_app.sh on the tagged commit (or take CI's artifact), attach the .dmg and .zip to a GitHub Release (`gh release create vx.y.z dist/Shelfmark-x.y.z.dmg dist/Shelfmark-x.y.z.zip`). A bare .app can't be an asset (it's a folder).
v0.1.0 released 2026-12-08 (tag on 4f5b1cc). v0.5.1 (5267ab0; CLI only). v0.6.2 (7fc2c1c). v0.6.3 released 2026-12-08 (tag on 6b346b8, adds the icon): GitHub Release with the app (.dmg + .zip from CI), formula bumped.
