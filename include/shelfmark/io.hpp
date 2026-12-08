// SPDX-License-Identifier: GPL-3.0-or-later
// Platform and file-system layer for writing Steam's appinfo.vdf safely.
// Kept out of the appinfo core library, which stays free of platform code.
#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <set>
#include <span>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace shelfmark {

// True if the Steam client (process `steam_osx` on macOS) is running.
// For tests only, the environment variable SHELFMARK_STEAM_PROCESS_NAME
// names a different process to treat as Steam.
// Throws on platforms where this can't be checked.
bool isSteamRunning();

// Apps whose page the user has opened in Steam's library: Steam keeps a
// "<appid>.json" for each in userdata/<account>/config/librarycache/ (seen
// 2026-12-08: written when a game's library page is first shown; nothing local
// lists owned games reliably, licensecache is encrypted). `appinfo` must be
// <Steam>/appcache/appinfo.vdf; for any other path, or if nothing is found, the
// set is empty. All accounts on the Mac are combined. Never throws.
std::set<std::uint32_t> appsOpenedInLibrary(const std::filesystem::path& appinfo) noexcept;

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

struct BackupPolicy {
  std::filesystem::path dir;  // empty: next to the target
  std::size_t keep = 0;       // newest backups to keep after a successful write; 0: all
};

// atomicWrite, after first copying the existing `target` to
// "<dir>/<name>.bak-YYYYmmdd-HHMMSS[-N]" (never overwritten; dir is created).
// After the write succeeds, older backups of the same file in that directory
// beyond `policy.keep` are deleted; only names in exactly that pattern are
// touched. `target` must exist. Returns the new backup's path.
std::filesystem::path safeReplace(const std::filesystem::path& target,
                                  std::span<const std::uint8_t> bytes,
                                  const ReplaceHooks& hooks, const BackupPolicy& policy = {});

// Backups of a file named `fileName` in `dir` (as safeReplace names them),
// newest first. Empty if the directory doesn't exist.
std::vector<std::filesystem::path> listBackups(const std::filesystem::path& dir, std::string_view fileName);

// ~/Library/Application Support/steam-shelfmark/backups on macOS.
std::filesystem::path defaultBackupDir();

// Where the saved edits live:
// ~/Library/Application Support/steam-shelfmark/overrides.json on macOS
// ($XDG_CONFIG_HOME or ~/.config elsewhere). Throws if HOME is unset.
std::filesystem::path defaultOverridesPath();

// The lock could not be taken in time: another process holds it.
struct LockBusy : std::runtime_error {
  using std::runtime_error::runtime_error;
};

// An exclusive advisory lock (flock(2)) on `lockFile`, created if missing
// (with its directory), held until destruction. It serializes processes,
// and separate FileLock objects in one process exclude each other too.
class FileLock {
 public:
  // Waits up to `timeout`; throws LockBusy if the lock isn't free by then,
  // std::runtime_error if the file can't be opened.
  FileLock(const std::filesystem::path& lockFile, std::chrono::milliseconds timeout);
  ~FileLock();
  FileLock(FileLock&& other) noexcept;
  FileLock& operator=(FileLock&&) = delete;
  FileLock(const FileLock&) = delete;
  FileLock& operator=(const FileLock&) = delete;

 private:
  int fd_ = -1;
};

}  // namespace shelfmark
