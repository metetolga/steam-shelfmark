// SPDX-License-Identifier: GPL-3.0-or-later
// The CLI commands that change files (set-name, set-sortas, apply, remove)
// and list-overrides / backups. They call shelfmark::Session and only format
// its results; the logic lives in the library.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

#include "appinfo/appinfo.hpp"
#include "shelfmark/session.hpp"

namespace cli {

struct Context {
  shelfmark::Session& session;
  bool dryRun = false;
  bool saveOnly = false;        // --save-only: save as pending, don't touch appinfo.vdf
  bool whenSteamQuits = false;  // apply --when-steam-quits

  shelfmark::WriteMode mode() const {
    return dryRun     ? shelfmark::WriteMode::DryRun
           : saveOnly ? shelfmark::WriteMode::SaveOnly
                      : shelfmark::WriteMode::Apply;
  }
};

// A decimal app id, all of it ("70abc" is rejected). Throws std::invalid_argument.
std::uint32_t parseAppId(std::string_view s);
// The app's entry, or an error that says how to find app ids.
const appinfo::AppEntry& requireApp(const appinfo::AppInfoFile& f, std::uint32_t id);
// Throw a runtime_error for a failed Status, with CLI hints added (e.g. how to
// find app ids). `appinfoGiven`: -f was used.
[[noreturn]] void fail(const shelfmark::Status& status, bool appinfoGiven = true);

int cmdSet(Context& ctx, std::uint32_t appId, shelfmark::Field field, const std::string& value);
int cmdApply(Context& ctx);
int cmdListOverrides(Context& ctx);
int cmdRemove(Context& ctx, std::uint32_t appId, shelfmark::RevertFields fields);
// Lists backups without reading appinfo.vdf, so it works when that file is broken.
int cmdBackups(const std::filesystem::path& appinfoPath);

}  // namespace cli
