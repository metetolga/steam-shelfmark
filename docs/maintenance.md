# Maintenance

What keeps steam-shelfmark and Shelfmark working, and when. Most months there is
nothing to do. Releasing is in CLAUDE.md ("Releasing"); this file doesn't repeat it.

## After a big Steam client update
Steam's file format and behaviour are undocumented and can change at any time.
With Steam quit:

```sh
steam-shelfmark verify            # read-only: parses the file, checks the hashes
steam-shelfmark list-overrides    # are the saved edits still in effect?
```

Then rename one game in Shelfmark (or with `set-sortas`), start Steam, check it
shows, and restore it.

- **`verify` fails to parse, or reports an unknown version:** the format changed.
  The parser refuses versions it doesn't know, so nothing gets written. Look at
  how other appinfo.vdf readers handled it (SteamDatabase's parsers usually update
  within days), add the new layout with a synthetic fixture in `tests/fixtures.hpp`,
  then repeat the manual tests in `docs/manual-test-set-name.md` and
  `docs/manual-test-set-sortas.md`, and record the result under "Confirmed format
  facts" in CLAUDE.md.
- **Parses, but Steam drops or rejects our edits:** most likely Steam started
  checking `textHash` (we can only reproduce it for some apps; see CLAUDE.md).
- **The Games filter shows every game/demo instead of your library:** Steam moved
  or dropped `userdata/*/config/librarycache/`. The fallback keeps the app usable;
  find the new place before fixing it.
- **The app no longer notices Steam quitting:** the process may not be called
  `steam_osx` any more (`ps -axco comm | grep -i steam`).

## Every September: new macOS and Xcode
Apple ships betas at WWDC in June and the release in September.

1. Install the new macOS and the new Xcode (`xcode-select -p` should point at it).
2. `swift build && swift test`, the CMake build + ctest, and fix new warnings.
3. Run `docs/manual-test-app.md` on the new macOS (editing, restore, apply when
   Steam quits). SwiftUI tables and focus behaviour sometimes change.
4. Move the CI runner pins in `.github/workflows/ci.yml` (`macos-26` → the new
   one; the `ubuntu-` pin only when GitHub retires it). Check the CI log's
   "Show Xcode version" step and `swift format --version`; if CI's swift-format
   flags code that passes locally, format to what CI wants (see CLAUDE.md).
5. Download the latest release's .dmg and check it still opens through
   Privacy & Security → Open Anyway (`docs/manual-test-app-download.md`).
6. Update the "2026-12-08: CI … local …" swift-format note in CLAUDE.md.

## Automatic: Dependabot and the monthly CI run
- **Dependabot** (`.github/dependabot.yml`) opens one PR a month when the GitHub
  Actions CI uses have new versions. Merge it once CI is green. Major versions
  can need a look at the action's release notes (inputs renamed, etc.).
- **CI runs on the 1st of every month** even without a commit, and can be started
  by hand (Actions → CI → Run workflow). A failure there means something outside
  the repo changed: a runner image, Homebrew, nlohmann-json. GitHub emails you.
  GitHub turns scheduled runs off after 60 days without activity in the repo;
  re-enable them in the Actions tab.

## When releasing
Follow "Releasing" in CLAUDE.md. Homebrew adds rules to `brew audit --strict`
and `brew style` over time, so a release can show new complaints about the
formula in `~/code/homebrew-tap` that weren't there last time: fix them in the
tap then; they don't affect the code.

## Watch, no deadline
- **Apple's rules for apps that aren't notarized.** macOS 15 removed the
  right-click → Open bypass. If a future macOS makes ad-hoc signed apps much
  harder to open, a Developer ID ($99/year) plus notarization is the fix.
- **Intel Macs.** Apple named macOS 26 the last release for Intel Macs. Once
  supporting them stops being worth it, drop x86_64 from `macos/make_app.sh`
  and the `lipo -archs` check in CI.
- **The minimum macOS (14).** Raise it when a newer SwiftUI feature is worth it.

## Bug reports
Ask for: the Steam client build (Steam → About Steam), the macOS version, the
Shelfmark or `steam-shelfmark --version`, and the output of
`steam-shelfmark verify`. For the app's apply-on-quit, the log from
`log stream --level info --predicate 'subsystem == "io.github.metetolga.steam-shelfmark"'`
while reproducing it. Never ask for the user's appinfo.vdf to be attached
publicly: it lists apps from their account.
