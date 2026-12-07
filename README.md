# steam-shelfmark

Rename games in your Steam library, locally. A small C++ core reads and writes
Steam's `appcache/appinfo.vdf`; a CLI sits on top, and a native macOS app will
sit on top of that.

Changes are local only, and Steam overwrites them when it refreshes app info,
so the plan is to keep your renames in a file and reapply them.

## Layout

```
include/appinfo/   public API: appinfo.hpp (file format), kv.hpp (binary KeyValues), sha1.hpp
src/core/          library implementation; bytes.hpp is internal
src/cli/           `steam-shelfmark` command-line tool
tests/             synthetic v27/v28/v29 files, parse + byte-identical round-trip
macos/             SwiftUI front end (later)
```

## Build

Requires CMake 3.20+, a C++20 compiler and nlohmann/json (`brew install nlohmann-json`).

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build
```

## Use

```sh
./build/steam-shelfmark info
./build/steam-shelfmark list "tomb raider"
./build/steam-shelfmark dump 2478970
./build/steam-shelfmark verify        # do the stored binary hashes match SHA-1 of each blob?
./build/steam-shelfmark roundtrip     # parse + re-encode your real file, compare bytes
./build/steam-shelfmark header 1086940
./build/steam-shelfmark set-name 1086940 "Baldur's Gate 3 (custom)" --dry-run
./build/steam-shelfmark set-name 1086940 "Baldur's Gate 3 (custom)"
./build/steam-shelfmark set-sortas 1086940 "AAA Baldur's Gate 3"
./build/steam-shelfmark set-sortas 1086940 --remove
```

`set-name` and `set-sortas` refuse while Steam is running, writes a timestamped backup next to
the file, writes a temp file, re-parses and checks it, then renames it into place.
Both have been checked against a real Steam on macOS (see `docs/manual-test-set-*.md`).

## Roadmap

1. **Parser + round-trip**: confirmed on a real v29 file.
2. **Rename**: `set-name` and `set-sortas`, both checked in Steam.
3. **Overrides file** ← next.
   JSON of `appid → {name, sortas}`, plus `apply` to reapply everything.
4. **macOS app**: SwiftUI table + search, "quit Steam → patch → relaunch" button,
   calling the core through Swift/C++ interop.
