// SPDX-License-Identifier: GPL-3.0-or-later
// The user's saved edits ("overrides"), stored as JSON:
//
//   {
//     "version": 3,
//     "apps": {
//       "1086940": {
//         "name": "Baldur's Gate 3 [x]",          // optional: what to set
//         "sortas": "ZZZ Baldur's Gate 3",         // optional: what to set
//         "original": {                            // what Steam had before our first edit
//           "name": "Baldur's Gate 3",
//           "sortas": null                         // null: Steam had no sortas
//         },
//         "pending": true,                         // optional: saved, not yet in appinfo.vdf
//         "restore": ["sortas"],                   // optional: put these originals back on the next apply
//         "replaces": {"name": "BG3"}              // optional, only while pending: our earlier
//       }                                          // value, still in appinfo.vdf (not Valve's)
//     }
//   }
//
// Version 2 added "pending" and "restore", version 3 "replaces". Older files
// are read as is and written back as version 3.
//
// A missing "original" field means "not recorded yet" (e.g. an entry written by
// hand); it is filled in from appinfo.vdf the next time the override is applied.
// The JSON library stays an implementation detail: nothing here exposes it.
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace shelfmark {

struct OverridesError : std::runtime_error {
  using std::runtime_error::runtime_error;
};

// What Steam had in a field before our first edit of it.
struct Original {
  bool recorded = false;
  std::optional<std::string> value;  // nullopt: the key was absent
};

struct AppOverride {
  std::optional<std::string> name;
  std::optional<std::string> sortas;
  Original originalName;
  Original originalSortas;
  // Saved while appinfo.vdf couldn't be written (Steam running): not in
  // effect yet. Cleared once applied.
  bool pending = false;
  // Removal queued the same way: on the next apply, put the original of these
  // fields back (where appinfo.vdf still has our value), then drop them.
  bool restoreName = false;
  bool restoreSortas = false;
  // A pending value that replaces an earlier edit of ours: the earlier value,
  // still in appinfo.vdf until applied. It's ours, not Valve's, so it's never
  // recorded as the original, and restoring treats it as ours. Only while pending.
  std::optional<std::string> replacesName;
  std::optional<std::string> replacesSortas;

  bool empty() const { return !name && !sortas; }
};

struct Overrides {
  static constexpr int kVersion = 3;        // written
  static constexpr int kOldestVersion = 1;  // still read

  std::map<std::uint32_t, AppOverride> apps;  // ordered by app id

  // Throws OverridesError naming the file position or JSON path that's wrong.
  static Overrides parse(std::string_view json);
  // A missing file is an empty set of overrides.
  static Overrides load(const std::filesystem::path& path);

  // Pretty-printed, apps in app-id order, UTF-8 kept as is; ends with a newline.
  std::string toJson() const;
};

}  // namespace shelfmark
