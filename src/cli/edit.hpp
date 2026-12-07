// SPDX-License-Identifier: GPL-3.0-or-later
// The CLI commands that change files: set-name, set-sortas, apply, remove,
// plus list-overrides, which reads the same state.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "appinfo/appinfo.hpp"
#include "shelfmark/apply.hpp"

namespace cli {

struct Context {
  std::filesystem::path appinfoPath;
  std::filesystem::path overridesPath;
  const appinfo::AppInfoFile& file;  // appinfoPath as parsed
  bool dryRun = false;
};

enum class Field { Name, SortAs };

// A decimal app id, all of it ("70abc" is rejected). Throws std::invalid_argument.
std::uint32_t parseAppId(std::string_view s);
// The app's entry, or an error that says how to find app ids.
const appinfo::AppEntry& requireApp(const appinfo::AppInfoFile& f, std::uint32_t id);
// Read appinfo.vdf with errors that say what's wrong; `isDefault`: no -f given.
std::vector<std::uint8_t> readAppinfo(const std::filesystem::path& path, bool isDefault);

// Save the edit to the overrides file, then apply it to appinfo.vdf.
int cmdSet(const Context& ctx, std::uint32_t appId, Field field, const std::string& value);
// Apply every saved edit in one write.
int cmdApply(const Context& ctx);
// Saved edits and whether appinfo.vdf currently has them. Read-only.
int cmdListOverrides(const Context& ctx);
// Restore the recorded originals in appinfo.vdf, then forget the edit.
int cmdRemove(const Context& ctx, std::uint32_t appId, shelfmark::RevertFields fields);
// List the backups of `appinfoPath`, newest first, with how to restore one.
// Doesn't read appinfo.vdf, so it works when that file is broken.
int cmdBackups(const std::filesystem::path& appinfoPath);

inline constexpr std::size_t kBackupsKept = 10;

}  // namespace cli
