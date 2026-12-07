// SPDX-License-Identifier: GPL-3.0-or-later
// The CLI commands that change files: set-name, set-sortas, apply, remove,
// plus list-overrides, which reads the same state.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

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

// Save the edit to the overrides file, then apply it to appinfo.vdf.
int cmdSet(const Context& ctx, std::uint32_t appId, Field field, const std::string& value);
// Apply every saved edit in one write.
int cmdApply(const Context& ctx);
// Saved edits and whether appinfo.vdf currently has them. Read-only.
int cmdListOverrides(const Context& ctx);
// Restore the recorded originals in appinfo.vdf, then forget the edit.
int cmdRemove(const Context& ctx, std::uint32_t appId, shelfmark::RevertFields fields);

}  // namespace cli
