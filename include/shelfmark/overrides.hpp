// SPDX-License-Identifier: GPL-3.0-or-later
// The user's saved edits ("overrides"), stored as JSON:
//
//   {
//     "version": 1,
//     "apps": {
//       "1086940": {
//         "name": "Baldur's Gate 3 [x]",          // optional: what to set
//         "sortas": "ZZZ Baldur's Gate 3",         // optional: what to set
//         "original": {                            // what Steam had before our first edit
//           "name": "Baldur's Gate 3",
//           "sortas": null                         // null: Steam had no sortas
//         }
//       }
//     }
//   }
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

  bool empty() const { return !name && !sortas; }
};

struct Overrides {
  static constexpr int kVersion = 1;

  std::map<std::uint32_t, AppOverride> apps;  // ordered by app id

  // Throws OverridesError naming the file position or JSON path that's wrong.
  static Overrides parse(std::string_view json);
  // A missing file is an empty set of overrides.
  static Overrides load(const std::filesystem::path& path);

  // Pretty-printed, apps in app-id order, UTF-8 kept as is; ends with a newline.
  std::string toJson() const;
};

}  // namespace shelfmark
