// SPDX-License-Identifier: GPL-3.0-or-later
// Platform and file-system layer for writing Steam's appinfo.vdf safely.
// Kept out of the appinfo core library, which stays free of platform code.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <span>
#include <vector>

namespace shelfmark {

// True if the Steam client (process `steam_osx` on macOS) is running.
// Throws on platforms where this can't be checked.
bool isSteamRunning();

struct ReplaceHooks {
  // Gets the temp file's bytes as re-read from disk; throw to abort.
  std::function<void(std::span<const std::uint8_t>)> validate;
  // Called right before the rename; throw to abort (e.g. Steam started meanwhile).
  std::function<void()> beforeCommit;
};

// Write `bytes` to `target` without a moment where it's half-written:
//   1. write a temp file in the same directory and fsync it,
//   2. re-read it and pass it to hooks.validate,
//   3. hooks.beforeCommit, then rename(2) it over target and fsync the directory.
// Creates missing parent directories; `target` need not exist (a new file gets
// mode 0644, an existing one keeps its mode). The temp file is removed if any
// step fails. No backup: see safeReplace.
void atomicWrite(const std::filesystem::path& target, std::span<const std::uint8_t> bytes,
                 const ReplaceHooks& hooks = {});

// atomicWrite, after first copying the existing `target` to
// "<name>.bak-YYYYmmdd-HHMMSS[-N]" next to it (never overwritten).
// `target` must exist. Returns the backup's path.
std::filesystem::path safeReplace(const std::filesystem::path& target,
                                  std::span<const std::uint8_t> bytes,
                                  const ReplaceHooks& hooks);

// Where the saved edits live:
// ~/Library/Application Support/steam-shelfmark/overrides.json on macOS
// ($XDG_CONFIG_HOME or ~/.config elsewhere). Throws if HOME is unset.
std::filesystem::path defaultOverridesPath();

}  // namespace shelfmark
