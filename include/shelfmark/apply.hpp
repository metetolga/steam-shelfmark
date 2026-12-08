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
  bool restored = false;         // a queued restore ("restore" fields) was carried out
  bool dropped = false;          // nothing was left of the override after the restore: it was removed
  std::string error;             // for Failed
};

struct ApplyReport {
  std::vector<AppApplyResult> apps;  // in app-id order
  bool fileChanged = false;          // `file` was modified
  bool overridesChanged = false;     // `overrides` was modified (originals recorded)
};

// Apply every override to `file` (setName / setSortAs, which rehash).
// First, fields queued for restoring (restoreName / restoreSortas) get their
// original back (as revertOverride does) and are dropped from the override;
// an override left empty is removed. Then, for each remaining field, the
// value currently in the file is:
//  - our value (or the earlier value of ours a pending edit replaces,
//    `replacesName` / `replacesSortas`): nothing to record;
//  - otherwise, if no original is recorded yet: recorded as the original
//    (unless it already equals our value, then the original stays unknown);
//  - otherwise, if it's neither our value nor the recorded original, Valve
//    changed it: it becomes the new recorded original.
// Then the field is set to our value. An app that ends up with all its
// values in effect is no longer pending, and its `replaces` values are dropped.
ApplyReport applyOverrides(appinfo::AppInfoFile& file, Overrides& overrides);

struct RevertFields {
  bool name = true;
  bool sortas = true;
};

// Put the recorded originals of `ov` back into app `appId`, for the chosen
// fields. A field is only reverted if the file still holds our value (the
// saved one, or the earlier one a pending edit replaces; so a
// newer value from Valve is never clobbered) and its original is recorded.
// A recorded "no sortas" removes the sortas. Returns true if `file` changed.
bool revertOverride(appinfo::AppInfoFile& file, std::uint32_t appId, const AppOverride& ov,
                    RevertFields fields = {});

}  // namespace shelfmark
