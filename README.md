# retitle

Rename games in your Steam library, locally. A small C++ core reads and writes
Steam's `appcache/appinfo.vdf`; a CLI sits on top, and a native macOS app will
sit on top of that.

Changes are local only, and Steam overwrites them when it refreshes app info,
so the plan is to keep your renames in a file and reapply them.

## Layout

```
include/appinfo/   public API: appinfo.hpp (file format), kv.hpp (binary KeyValues), sha1.hpp
src/core/          library implementation; bytes.hpp is internal
src/cli/           `retitle` command-line tool
tests/             synthetic v27/v28/v29 files, parse + byte-identical round-trip
macos/             SwiftUI front end (later)
```

## Build

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build
```

## Use

```sh
./build/retitle info
./build/retitle list "tomb raider"
./build/retitle dump 2478970
./build/retitle verify        # do the stored binary hashes match SHA-1 of each blob?
./build/retitle roundtrip     # parse + re-encode your real file, compare bytes
./build/retitle header 1086940
./build/retitle set-name 1086940 "Baldur's Gate 3 (custom)" --dry-run
./build/retitle set-name 1086940 "Baldur's Gate 3 (custom)"
./build/retitle set-sortas 1086940 "AAA Baldur's Gate 3"
./build/retitle set-sortas 1086940 --remove
```

`set-name` and `set-sortas` refuse while Steam is running, writes a timestamped backup next to
the file, writes a temp file, re-parses and checks it, then renames it into place.
`set-name` has been checked against a real Steam; `set-sortas` is experimental
until `docs/manual-test-set-sortas.md` has been run.

## Roadmap

1. **Parser + round-trip**: confirmed on a real v29 file.
2. **Rename** ← you are here. `set-name` done and checked in Steam; `set-sortas` done, manual test pending.
3. **Overrides file**: JSON of `appid → {name, sortas}`, plus `apply` to reapply everything.
4. **macOS app**: SwiftUI table + search, "quit Steam → patch → relaunch" button,
   calling the core through Swift/C++ interop.
