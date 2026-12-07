// SPDX-License-Identifier: GPL-3.0-or-later
// Reader/writer for Steam's appcache/appinfo.vdf.
//
// Layout (all little-endian):
//   u32 magic            0x07564427 (v27) / 0x07564428 (v28) / 0x07564429 (v29)
//   u32 universe
//   i64 stringTableOffset                      (v29+ only)
//   repeated entries until an appId of 0:
//     u32 appId
//     u32 size           bytes after this field, up to the end of the entry
//     u32 infoState
//     u32 lastUpdated
//     u64 picsToken
//     u8[20] textHash    SHA-1 of the text-VDF form
//     u32 changeNumber
//     u8[20] binaryHash  SHA-1 of the binary KV blob     (v28+ only)
//     KV blob            binary KeyValues, see kv.hpp
//   u32 0                end marker
//   string table         u32 count + NUL-terminated strings (v29+ only)
#pragma once

#include <cstdint>
#include <filesystem>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "appinfo/kv.hpp"
#include "appinfo/sha1.hpp"

namespace appinfo {

inline constexpr std::uint32_t kMagicV27 = 0x07564427;
inline constexpr std::uint32_t kMagicV28 = 0x07564428;
inline constexpr std::uint32_t kMagicV29 = 0x07564429;

struct AppEntry {
  std::uint32_t appId = 0;
  std::uint32_t infoState = 0;
  std::uint32_t lastUpdated = 0;
  std::uint64_t picsToken = 0;
  Sha1Digest textHash{};
  std::uint32_t changeNumber = 0;
  Sha1Digest binaryHash{};  // meaningful for v28+

  std::vector<std::uint8_t> rawBlob;  // KV bytes exactly as read (for hash checks)
  KvNode data;                        // parsed tree; this is what gets written back

  const std::string* name() const;  // appinfo/common/name, if present
};

struct AppInfoFile {
  int version = 0;  // 27, 28 or 29
  std::uint32_t universe = 0;
  std::vector<AppEntry> apps;
  std::vector<std::string> stringTable;  // v29+

  bool hasBinaryHash() const { return version >= 28; }
  bool hasStringTable() const { return version >= 29; }

  static AppInfoFile parse(std::span<const std::uint8_t> bytes);
  static AppInfoFile load(const std::filesystem::path& path);

  // Re-encodes every entry from `data`; sizes and the string-table offset are
  // recomputed, hashes are written as stored (recomputing them comes with editing).
  std::vector<std::uint8_t> serialize() const;

  AppEntry* find(std::uint32_t appId);
  const AppEntry* find(std::uint32_t appId) const;

  // Replace appinfo/common/name of an existing app and recompute the entry's
  // blob and both hashes (rehash). Throws if the app or its name is missing.
  void setName(std::uint32_t appId, std::string name);

  // Set appinfo/common/sortas, adding it after the existing keys of `common`
  // if absent, then rehash. In v29 files a missing "sortas" key is appended to
  // the end of the string table, so every existing index (and every other
  // entry's bytes) stays the same. Throws if the app has no common section.
  void setSortAs(std::uint32_t appId, std::string sortAs);

  // Remove appinfo/common/sortas if present (the string-table key stays, since
  // other apps may use it), then rehash. Returns false if there was none.
  bool removeSortAs(std::uint32_t appId);

  // String-table index of `key`, appending it if missing. v29+ only.
  std::uint32_t internKey(std::string_view key);

  // Re-encode e.data into e.rawBlob, then set binaryHash = SHA-1(rawBlob) and
  // textHash = SHA-1(textVdfForHash(data)).
  void rehash(AppEntry& e) const;
};

// Parse `bytes` and require that it encodes exactly `expected`: same header,
// string table and entries (all header fields and blobs), and every binary
// hash matching its blob. Throws std::runtime_error describing the first
// difference. Used to check a new file before it replaces the original.
void checkEncoding(const AppInfoFile& expected, std::span<const std::uint8_t> bytes);

// Require that `after` differs from `before` only in the apps in `appIds`: same
// header, before's string table is a prefix of after's (keys only appended),
// same apps in the same order, and every other entry identical.
// Throws std::logic_error.
void checkOnlyAppsChanged(const AppInfoFile& before, const AppInfoFile& after,
                          const std::set<std::uint32_t>& appIds);
inline void checkOnlyAppChanged(const AppInfoFile& before, const AppInfoFile& after, std::uint32_t appId) {
  checkOnlyAppsChanged(before, after, {appId});
}

std::vector<std::uint8_t> readFile(const std::filesystem::path& path);
void writeFile(const std::filesystem::path& path, std::span<const std::uint8_t> bytes);

// Where Steam keeps appinfo.vdf on this platform (first existing candidate,
// or the primary guess if none exist).
std::filesystem::path defaultAppInfoPath();

}  // namespace appinfo
