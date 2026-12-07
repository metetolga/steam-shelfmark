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

## Use (read-only so far)

```sh
./build/retitle info
./build/retitle list "tomb raider"
./build/retitle dump 2478970
./build/retitle verify        # do the stored binary hashes match SHA-1 of each blob?
./build/retitle roundtrip     # parse + re-encode your real file, compare bytes
```

Nothing writes to Steam's file yet. `roundtrip --out copy.vdf` writes only to the
path you give it and refuses to target Steam's own file.

## Roadmap

1. **Parser + round-trip** ← you are here. Run `verify` and `roundtrip` on a real file first.
2. **Rename**: `set-name` / `set-sortas`, recompute size + binary hash, back up the
   original, refuse to write while Steam is running.
3. **Overrides file**: JSON of `appid → {name, sortas}`, plus `apply` to reapply everything.
4. **macOS app**: SwiftUI table + search, "quit Steam → patch → relaunch" button,
   calling the core through Swift/C++ interop.
