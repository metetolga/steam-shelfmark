# retitle

Rename games (`common/name`, `common/sortas`) in Steam's local `appinfo.vdf` on macOS.
GPL-3.0. Scope is names only: no artwork, launch options or other metadata.

## Build & test
```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build
ctest --test-dir build --output-on-failure
```

## Layout
- `include/appinfo/`, `src/core/`: C++20 core library `appinfo` (no platform code except `defaultAppInfoPath`)
- `src/cli/main.cpp`: the `retitle` CLI
- `tests/`: synthetic files only, built in code
- `macos/`: SwiftUI app (later)

## Rules
- Tests never touch `~/Library/Application Support/Steam`. Manual checks on real data use a copy in a scratch dir.
- Never write Steam's file while Steam is running (process `steam_osx`). Back up with a timestamp, write a temp file in the same dir, re-parse it, then rename.
- Zero dependencies. One commit per reviewable step; each step builds and passes ctest.

## Confirmed format facts (from the real file)
Only list facts checked against a real `appinfo.vdf` (checked 2026-12-07, Steam build 1794536281, macOS arm64).
- The macOS file is v29 (`0x07564429`), universe 1, with an i64 string-table offset after the header.
- The layout in `appinfo.hpp` parses the whole file: 213 apps, 1646 string-table keys, no trailing bytes.
- `serialize()` reproduces the file byte for byte.
- `binaryHash` == SHA-1 of the KV blob exactly as stored (v29: keys as u32 string-table indices). 213/213 match.
