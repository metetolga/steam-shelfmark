// SPDX-License-Identifier: GPL-3.0-or-later
// Applying saved overrides to an in-memory appinfo.vdf, and reverting them.
// Pure: nothing here touches the file system.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "appinfo/appinfo.hpp"
#include "shelfmark/overrides.hpp"

namespace shelfmark {

enum class ApplyStatus {
  Applied,         // at least one field was changed in the file
  AlreadyApplied,  // the file already had every overridden value
  MissingApp,      // the app isn't in appinfo.vdf; the override is kept
  Failed,          // the app's data can't take the edit (see `error`); nothing changed for it
};

struct AppApplyResult {
  std::uint32_t appId = 0;
  ApplyStatus status = ApplyStatus::AlreadyApplied;
  bool originalUpdated = false;  // a recorded original was set or replaced
  std::string error;             // for Failed
};

struct ApplyReport {
  std::vector<AppApplyResult> apps;  // in app-id order
  bool fileChanged = false;          // `file` was modified
  bool overridesChanged = false;     // `overrides` was modified (originals recorded)
};

// Apply every override to `file` (setName / setSortAs, which rehash).
// For each overridden field, the value currently in the file is:
//  - our value: nothing to do;
//  - otherwise, if no original is recorded yet: recorded as the original
//    (unless it already equals our value, then the original stays unknown);
//  - otherwise, if it's neither our value nor the recorded original, Valve
//    changed it: it becomes the new recorded original.
// Then the field is set to our value.
ApplyReport applyOverrides(appinfo::AppInfoFile& file, Overrides& overrides);

struct RevertFields {
  bool name = true;
  bool sortas = true;
};

// Put the recorded originals of `ov` back into app `appId`, for the chosen
// fields. A field is only reverted if the file still holds our value (so a
// newer value from Valve is never clobbered) and its original is recorded.
// A recorded "no sortas" removes the sortas. Returns true if `file` changed.
bool revertOverride(appinfo::AppInfoFile& file, std::uint32_t appId, const AppOverride& ov,
                    RevertFields fields = {});

}  // namespace shelfmark
