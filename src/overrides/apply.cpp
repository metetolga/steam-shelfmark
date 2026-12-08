// SPDX-License-Identifier: GPL-3.0-or-later
#include "shelfmark/apply.hpp"

#include <optional>
#include <stdexcept>

namespace shelfmark {
namespace {

using appinfo::AppEntry;
using appinfo::AppInfoFile;
using appinfo::KvNode;
using appinfo::KvType;

std::optional<std::string> commonString(const AppEntry& e, std::string_view key) {
  const KvNode* n = e.data.findPath({"appinfo", "common", key});
  if (n && n->type == KvType::String) return n->value;
  return std::nullopt;
}

// Is `current` (in the file) a value of ours: the saved one, or the earlier
// one a pending edit replaces?
bool isOurs(const std::optional<std::string>& current, const std::string& ours,
            const std::optional<std::string>& replaces) {
  return current == ours || (replaces && current == *replaces);
}

// Keeps `original` up to date with what Steam has in the file (see apply.hpp).
// Returns true if it changed.
bool trackOriginal(Original& original, const std::optional<std::string>& current, const std::string& ours,
                   const std::optional<std::string>& replaces) {
  if (isOurs(current, ours, replaces)) return false;
  if (!original.recorded || current != original.value) {
    original.recorded = true;
    original.value = current;
    return true;
  }
  return false;
}

}  // namespace

ApplyReport applyOverrides(AppInfoFile& file, Overrides& overrides) {
  ApplyReport report;
  for (auto& [id, ov] : overrides.apps) {
    AppApplyResult r{.appId = id};
    const AppEntry* e = file.find(id);
    if (!e) {
      r.status = ApplyStatus::MissingApp;
      report.apps.push_back(std::move(r));
      continue;
    }

    // On failure, put this app's entry and the string table back, so a failed
    // app leaves both the file and its override untouched.
    const AppEntry savedEntry = *e;
    const auto savedTable = file.stringTable;
    AppOverride updated = ov;
    try {
      bool changed = false;
      bool overrideChanged = false;

      // Queued restores first: put the originals back, then forget those fields.
      if (updated.restoreName || updated.restoreSortas) {
        changed |= revertOverride(file, id, updated, {.name = updated.restoreName, .sortas = updated.restoreSortas});
        if (updated.restoreName) updated.name.reset(), updated.originalName = {}, updated.replacesName.reset();
        if (updated.restoreSortas) updated.sortas.reset(), updated.originalSortas = {}, updated.replacesSortas.reset();
        updated.restoreName = updated.restoreSortas = false;
        r.restored = overrideChanged = true;
      }

      e = file.find(id);
      const auto curName = commonString(*e, "name");
      const auto curSort = commonString(*e, "sortas");
      if (updated.name) {
        if (!curName) throw std::runtime_error("app has no common/name to override");
        r.originalUpdated |= trackOriginal(updated.originalName, curName, *updated.name, updated.replacesName);
        if (curName != *updated.name) {
          file.setName(id, *updated.name);
          changed = true;
        }
      }
      if (updated.sortas) {
        r.originalUpdated |= trackOriginal(updated.originalSortas, curSort, *updated.sortas, updated.replacesSortas);
        if (curSort != *updated.sortas) {
          file.setSortAs(id, *updated.sortas);
          changed = true;
        }
      }
      if (updated.pending) updated.pending = false, overrideChanged = true;
      // Our values are in the file now; the earlier ones are gone.
      if (updated.replacesName || updated.replacesSortas)
        updated.replacesName.reset(), updated.replacesSortas.reset(), overrideChanged = true;
      overrideChanged |= r.originalUpdated;

      report.fileChanged |= changed;
      r.status = changed ? ApplyStatus::Applied : ApplyStatus::AlreadyApplied;
      if (overrideChanged) {
        r.dropped = updated.empty();
        ov = std::move(updated);
        report.overridesChanged = true;
      }
    } catch (const std::exception& ex) {
      *file.find(id) = savedEntry;
      file.stringTable = savedTable;
      r.status = ApplyStatus::Failed;
      r.originalUpdated = r.restored = r.dropped = false;
      r.error = ex.what();
    }
    report.apps.push_back(std::move(r));
  }
  std::erase_if(overrides.apps, [](const auto& kv) { return kv.second.empty(); });
  return report;
}

bool revertOverride(AppInfoFile& file, std::uint32_t appId, const AppOverride& ov, RevertFields fields) {
  const AppEntry* e = file.find(appId);
  if (!e) return false;
  bool changed = false;
  if (fields.name && ov.name && ov.originalName.recorded && ov.originalName.value &&
      isOurs(commonString(*e, "name"), *ov.name, ov.replacesName)) {
    file.setName(appId, *ov.originalName.value);
    changed = true;
    e = file.find(appId);
  }
  if (fields.sortas && ov.sortas && ov.originalSortas.recorded &&
      isOurs(commonString(*e, "sortas"), *ov.sortas, ov.replacesSortas)) {
    if (ov.originalSortas.value)
      file.setSortAs(appId, *ov.originalSortas.value);
    else
      file.removeSortAs(appId);
    changed = true;
  }
  return changed;
}

}  // namespace shelfmark
