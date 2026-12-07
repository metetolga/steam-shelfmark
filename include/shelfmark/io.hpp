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

// Replace `target` with `bytes`:
//   1. copy target to "<name>.bak-YYYYmmdd-HHMMSS[-N]" next to it (never overwritten),
//   2. write bytes to a temp file in the same directory and fsync it,
//   3. re-read the temp file and pass it to hooks.validate,
//   4. hooks.beforeCommit, then rename(2) the temp file over target and fsync the directory.
// The temp file is removed if any step fails. Returns the backup's path.
std::filesystem::path safeReplace(const std::filesystem::path& target,
                                  std::span<const std::uint8_t> bytes,
                                  const ReplaceHooks& hooks);

}  // namespace shelfmark
