// SPDX-License-Identifier: GPL-3.0-or-later
#include "edit.hpp"

#include <charconv>
#include <iomanip>
#include <iostream>
#include <optional>
#include <sstream>
#include <stdexcept>

#include "shelfmark/io.hpp"

namespace fs = std::filesystem;
using namespace appinfo;
using namespace shelfmark;

namespace cli {
namespace {

std::string show(const std::optional<std::string>& s) { return s ? "\"" + *s + "\"" : "none"; }
std::string show(const Original& o) { return o.recorded ? show(o.value) : "not recorded"; }
const char* key(Field f) { return f == Field::Name ? "name" : "sortas"; }

std::string appLabel(std::uint32_t id, const std::optional<std::string>& name) {
  return std::to_string(id) + (name ? " (" + *name + ")" : "");
}

std::string padded(const char* k) {
  std::ostringstream o;
  o << std::left << std::setw(8) << (std::string(k) + ":");
  return o.str();
}

// "  name:   "A" -> "B"" for each changed field.
void printChanges(const std::vector<FieldChange>& changes) {
  for (const auto& c : changes)
    std::cout << "  " << padded(key(c.field)) << show(c.before) << " -> " << show(c.after) << "\n";
}

void printAppended(const std::vector<std::string>& keys, std::size_t tableSizeBefore) {
  if (keys.empty()) return;
  std::cout << "string table: " << tableSizeBefore << " -> " << tableSizeBefore + keys.size() << " keys (appended:";
  for (const auto& k : keys) std::cout << " \"" << k << "\"";
  std::cout << ")\n";
}

constexpr const char* kPendingNote =
    "pending: run `steam-shelfmark apply` once Steam has quit to put it into appinfo.vdf\n";

// What was written, in the order it happened (or would, in a dry run).
void printWrite(const WriteResult& w, const Paths& paths) {
  if (w.nothingToDo) {
    std::cout << "nothing to do\n";
    return;
  }
  if (w.dryRun) {
    if (w.savedOverrides) std::cout << "dry run: would save " << paths.overrides.string() << "\n";
    if (w.wroteAppinfo) std::cout << "dry run: would write " << paths.appinfo.string() << "\n";
    return;
  }
  auto saved = [&] {
    if (w.savedOverrides) std::cout << "saved " << paths.overrides.string() << "\n";
  };
  auto wrote = [&] {
    if (w.wroteAppinfo)
      std::cout << "backup " << w.backup.string() << "\n"
                << "wrote " << paths.appinfo.string() << "\n";
  };
  if (w.appinfoFirst)
    wrote(), saved();
  else
    saved(), wrote();
  if (w.pending) std::cout << kPendingNote;
}

// Errors found before any change was worked out (unknown app, a broken
// saved-edits file, ...) are reported alone; errors while writing (Steam
// running, a failed write) come after the change they stopped.
void failEarly(const Status& st) {
  if (!st.ok() && st.code != ErrorCode::SteamRunning && st.code != ErrorCode::WriteFailed) fail(st);
}

// For set and remove: while Steam runs, the edit can still be saved for later.
[[noreturn]] void failSuggestingSaveOnly(const Status& st) {
  if (st.code == ErrorCode::SteamRunning)
    fail({st.code, st.message + "\nTo save the edit now and apply it once Steam has quit, add --save-only."});
  fail(st);
}

const char* statusWord(ApplyStatus s) {
  switch (s) {
    case ApplyStatus::Applied:
      return "applied";
    case ApplyStatus::AlreadyApplied:
      return "already in effect";
    case ApplyStatus::MissingApp:
      return "not in appinfo.vdf (kept)";
    case ApplyStatus::Failed:
      return "FAILED";
  }
  return "?";
}

}  // namespace

std::uint32_t parseAppId(std::string_view s) {
  std::uint32_t id = 0;
  const auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), id);
  if (s.empty() || ec != std::errc() || p != s.data() + s.size() || id == 0)
    throw std::invalid_argument(
        "'" + std::string(s) + "' is not an app id (a number like 1086940; find it with: steam-shelfmark list <name>)");
  return id;
}

const AppEntry& requireApp(const AppInfoFile& f, std::uint32_t id) {
  const AppEntry* e = f.find(id);
  if (!e) fail({ErrorCode::UnknownApp, "app " + std::to_string(id) + " is not in appinfo.vdf"});
  return *e;
}

void fail(const Status& status, bool appinfoGiven) {
  std::string msg = status.message;
  switch (status.code) {
    case ErrorCode::UnknownApp:
      msg += "; find app ids with: steam-shelfmark list <name>";
      break;
    case ErrorCode::NoSavedEdit:
      if (msg.starts_with("no saved edit for app")) msg += " (see list-overrides)";
      break;
    case ErrorCode::AppinfoMissing:
      if (!appinfoGiven) msg += " Use -f <path> to choose another file.";
      break;
    default:
      break;
  }
  throw std::runtime_error(msg);
}

int cmdSet(Context& ctx, std::uint32_t appId, Field field, const std::string& value) {
  Session& s = ctx.session;
  const std::size_t tableBefore = s.file().stringTable.size();
  const auto r = s.setField(appId, field, value, ctx.mode());
  failEarly(r.status);

  std::cout << "app " << appLabel(appId, r.nameBefore) << "\n";
  printChanges(r.changes);
  if (r.changes.empty()) std::cout << "  appinfo.vdf already has this value\n";
  if (ctx.saveOnly && !r.changes.empty()) std::cout << "  (when applied)\n";
  printAppended(r.appendedKeys, tableBefore);
  printWrite(r.write, s.paths());
  if (!r.status.ok()) failSuggestingSaveOnly(r.status);
  return 0;
}

int cmdApply(Context& ctx) {
  Session& s = ctx.session;
  if (ctx.whenSteamQuits) {
    if (s.steamRunning()) {
      std::cout << "Steam is running; waiting for it to quit (Ctrl-C to stop)..." << std::endl;
      s.waitForSteamToQuit(-1);
      std::cout << "Steam has quit." << std::endl;
    } else {
      s.waitForSteamToQuit(-1);  // in case Steam is just finishing writing appinfo.vdf
    }
  }
  const std::size_t tableBefore = s.file().stringTable.size();
  const auto r = s.applyAll(ctx.dryRun ? WriteMode::DryRun : WriteMode::Apply);
  if (r.noSavedEdits) {
    std::cout << "no saved edits yet (" << s.paths().overrides.string() << ")\n";
    return 0;
  }
  failEarly(r.status);

  for (const auto& a : r.apps) {
    std::cout << std::left << std::setw(10) << a.appId << statusWord(a.status);
    if (a.nameAfter) std::cout << "  " << *a.nameAfter;
    std::cout << "\n";
    printChanges(a.changes);
    if (a.status == ApplyStatus::Failed) std::cout << "  " << a.error << "\n";
    if (a.restored)
      std::cout << (a.dropped ? "  restored the original; saved edit removed\n" : "  restored the original\n");
    if (a.originalUpdated && !a.dropped)
      std::cout << "  recorded original: name " << show(a.originalName) << ", sortas " << show(a.originalSortas)
                << "\n";
  }
  printAppended(r.appendedKeys, tableBefore);
  std::cout << r.applied << " applied, " << r.alreadyApplied << " already in effect, " << r.missing
            << " not in appinfo.vdf, " << r.failed << " failed\n";
  printWrite(r.write, s.paths());
  if (!r.status.ok()) fail(r.status);
  return r.failed ? 1 : 0;
}

int cmdListOverrides(Context& ctx) {
  Session& s = ctx.session;
  const auto r = s.listOverrides();
  if (!r.status.ok()) fail(r.status);
  if (r.noSavedEdits) {
    std::cout << "no saved edits yet (" << s.paths().overrides.string() << ")\n";
    return 0;
  }
  if (r.rows.empty()) {
    std::cout << "no saved edits (" << s.paths().overrides.string() << ")\n";
    return 0;
  }

  for (const auto& row : r.rows) {
    const char* status = row.state == OverrideState::Pending       ? "pending (run apply once Steam has quit)"
                         : row.state == OverrideState::Active      ? "active"
                         : row.state == OverrideState::Overwritten ? "overwritten by Steam (run apply)"
                         : row.state == OverrideState::MissingApp  ? "not in appinfo.vdf"
                                                                   : "error";
    std::cout << appLabel(row.appId, row.nameNow) << ": " << status << "\n";
    if (row.state == OverrideState::Error) std::cout << "  " << row.error << "\n";
    auto field = [&](const char* k, const std::optional<std::string>& ours, const Original& original,
                     const std::optional<std::string>& now, bool restore) {
      if (!ours) return;
      std::cout << "  " << padded(k) << show(ours) << "  (original: " << show(original) << ")";
      if (restore) std::cout << "  restore queued";
      if (row.state != OverrideState::MissingApp && now != ours) std::cout << "  now: " << show(now);
      std::cout << "\n";
    };
    field("name", row.saved.name, row.saved.originalName, row.nameNow, row.saved.restoreName);
    field("sortas", row.saved.sortas, row.saved.originalSortas, row.sortasNow, row.saved.restoreSortas);
  }

  if (s.steamRunning())
    std::cerr << "note: Steam is running; appinfo.vdf on disk shows the state from Steam's last quit\n";
  return 0;
}

int cmdRemove(Context& ctx, std::uint32_t appId, RevertFields fields) {
  Session& s = ctx.session;
  const auto r = s.remove(appId, fields, ctx.mode());
  failEarly(r.status);

  std::cout << "app " << appLabel(appId, r.nameBefore) << "\n";
  if (!r.appInFile) std::cout << "  not in appinfo.vdf; only forgetting the saved edit\n";
  for (const auto& f : r.fields) {
    std::cout << "  " << padded(key(f.field));
    switch (f.outcome) {
      case RevertOutcome::Restored:
        std::cout << show(f.before) << " -> " << show(f.after) << " (original restored)\n";
        break;
      case RevertOutcome::Forgotten:
        std::cout << "forgetting " << show(f.saved) << "\n";
        break;
      case RevertOutcome::SteamReplaced:
        std::cout << "left as " << show(f.before) << " (Steam already replaced our value)\n";
        break;
      case RevertOutcome::OriginalUnknown:
        std::cout << "left as " << show(f.before) << " (original unknown)\n";
        break;
      case RevertOutcome::NeverApplied:
        std::cout << "dropped the pending " << show(f.saved) << " (never applied)\n";
        break;
      case RevertOutcome::RestorePending:
        std::cout << show(f.before) << " -> " << show(f.original) << " on the next apply (restore queued)\n";
        break;
    }
  }
  printWrite(r.write, s.paths());
  if (!r.status.ok()) failSuggestingSaveOnly(r.status);
  return 0;
}

int cmdBackups(const fs::path& appinfoPath) {
  const fs::path dir = backupDirFor(appinfoPath);
  const auto backups = listBackups(dir, appinfoPath.filename().string());
  if (backups.empty()) {
    std::cout << "no backups of " << appinfoPath.string() << " yet (they go to " << dir.string() << ")\n";
  } else {
    std::cout << "backups of " << appinfoPath.string() << ", newest first (the newest " << kBackupsKept
              << " are kept):\n";
    for (const auto& b : backups) {
      std::error_code ec;
      const auto size = fs::file_size(b, ec);
      std::cout << "  " << b.string() << (ec ? "" : "  (" + std::to_string((size + 512) / 1024) + " KB)") << "\n";
    }
    std::cout << "\nto restore one (quit Steam first):\n  cp \"" << backups.front().string() << "\" \""
              << appinfoPath.string() << "\"\n";
  }

  // Backups made next to Steam's file by earlier versions.
  if (isSteamsAppinfo(appinfoPath)) {
    const auto old = listBackups(appinfoPath.parent_path(), appinfoPath.filename().string());
    if (!old.empty())
      std::cout << "\n"
                << old.size() << " older backup(s) next to appinfo.vdf, from earlier versions; delete with:\n"
                << "  rm \"" << appinfoPath.parent_path().string() << "\"/" << appinfoPath.filename().string()
                << ".bak-*\n";
  }
  return 0;
}

}  // namespace cli
