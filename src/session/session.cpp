// SPDX-License-Identifier: GPL-3.0-or-later
#include "shelfmark/session.hpp"

#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <set>
#include <stdexcept>
#include <thread>
#include <unordered_map>
#include <utility>

#include "shelfmark/io.hpp"
#include "shelfmark/overrides.hpp"

namespace fs = std::filesystem;
using namespace appinfo;

namespace shelfmark {
namespace {

// Thrown inside the session; turned into a Status at the API boundary.
struct Failure : std::runtime_error {
  Failure(ErrorCode code, const std::string& what) : std::runtime_error(what), code(code) {}
  ErrorCode code;
};

// Run `body(result)` and turn any exception into result.status. What `body`
// put into the result before failing (e.g. a write that already happened)
// is kept.
template <typename Result, typename Body>
Result guarded(Body&& body) noexcept {
  Result r;
  try {
    body(r);
  } catch (const Failure& e) {
    r.status = {e.code, e.what()};
  } catch (const OverridesError& e) {
    r.status = {ErrorCode::OverridesInvalid, e.what()};
  } catch (const LockBusy& e) {
    r.status = {ErrorCode::Busy, e.what()};
  } catch (const std::exception& e) {
    r.status = {ErrorCode::Internal, e.what()};
  } catch (...) {
    r.status = {ErrorCode::Internal, "unknown error"};
  }
  return r;
}

std::optional<std::string> commonString(const AppEntry& e, std::string_view key) {
  const KvNode* n = e.data.findPath({"appinfo", "common", key});
  if (n && n->type == KvType::String) return n->value;
  return std::nullopt;
}

// Looks the app up (a linear search): fine for one app, not inside a loop over all of them.
std::optional<std::string> commonString(const AppInfoFile& f, std::uint32_t id, std::string_view key) {
  const AppEntry* e = f.find(id);
  return e ? commonString(*e, key) : std::nullopt;
}

const char* key(Field f) { return f == Field::Name ? "name" : "sortas"; }

std::vector<FieldChange> diffFields(const AppInfoFile& before, const AppInfoFile& after, std::uint32_t id) {
  std::vector<FieldChange> out;
  for (Field f : {Field::Name, Field::SortAs}) {
    auto b = commonString(before, id, key(f)), a = commonString(after, id, key(f));
    if (b != a) out.push_back({f, std::move(b), std::move(a)});
  }
  return out;
}

std::vector<std::string> appendedKeys(const AppInfoFile& before, const AppInfoFile& after) {
  if (after.stringTable.size() <= before.stringTable.size()) return {};
  return {after.stringTable.begin() + static_cast<std::ptrdiff_t>(before.stringTable.size()), after.stringTable.end()};
}

std::span<const std::uint8_t> asBytes(const std::string& s) {
  return {reinterpret_cast<const std::uint8_t*>(s.data()), s.size()};
}

}  // namespace

// ---------------------------------------------------------------------------

Paths Paths::defaults() noexcept {
  Paths p;
  try {
    p.appinfo = defaultAppInfoPath();
    p.overrides = defaultOverridesPath();
  } catch (...) {
    // HOME unset: leave the path empty; operations needing it report it.
  }
  return p;
}

Session Session::open(const Paths& paths) noexcept {
  Session s;
  s.paths_ = paths;
  const fs::path& p = paths.appinfo;
  try {
    std::error_code ec;
    if (!fs::exists(p, ec)) {
      const bool isDefault = !p.empty() && p == defaultAppInfoPath();
      const std::string message = isDefault ? "Steam's appinfo.vdf not found at " + p.string() +
                                                  "\nIs Steam installed, and has it been started at least once?"
                                            : "no such file: " + p.string();
      s.status_ = {ErrorCode::AppinfoMissing, message};
      return s;
    }
    if (fs::is_directory(p, ec)) {
      s.status_ = {ErrorCode::AppinfoUnreadable, p.string() + " is a directory, not appinfo.vdf"};
      return s;
    }
    if (::access(p.c_str(), R_OK) != 0) {
      s.status_ = {ErrorCode::AppinfoUnreadable, "cannot read " + p.string() + ": " + std::strerror(errno)};
      return s;
    }
    s.bytes_ = readFile(p);
    try {
      s.file_ = AppInfoFile::parse(s.bytes_);
    } catch (const std::exception& e) {
      s.status_ = {ErrorCode::AppinfoInvalid,
                   p.string() + " is not a Steam appinfo.vdf this tool can read: " + e.what()};
    }
  } catch (const std::exception& e) {
    s.status_ = {ErrorCode::AppinfoUnreadable, "cannot read " + p.string() + ": " + e.what()};
  }
  return s;
}

Session Session::openAt(const std::string& appinfoPath, const std::string& overridesPath) noexcept {
  Paths p = Paths::defaults();
  try {
    if (!appinfoPath.empty()) p.appinfo = appinfoPath;
    if (!overridesPath.empty()) p.overrides = overridesPath;
  } catch (...) {
    Session s;
    s.status_ = {ErrorCode::Internal, "out of memory"};
    return s;
  }
  return open(p);
}

void Session::refreshFromDisk() {
  std::vector<std::uint8_t> now;
  try {
    now = readFile(paths_.appinfo);
  } catch (const std::exception& e) {
    throw Failure(ErrorCode::AppinfoUnreadable, "cannot read " + paths_.appinfo.string() + ": " + e.what());
  }
  if (now == bytes_) return;
  try {
    file_ = AppInfoFile::parse(now);
  } catch (const std::exception& e) {
    throw Failure(ErrorCode::AppinfoInvalid,
                  paths_.appinfo.string() + " is not a Steam appinfo.vdf this tool can read: " + e.what());
  }
  bytes_ = std::move(now);
}

std::optional<FileLock> Session::lockForWriting(WriteMode mode) const {
  if (mode == WriteMode::DryRun || paths_.overrides.empty()) return std::nullopt;
  return std::optional<FileLock>(std::in_place, paths_.overrides.parent_path() / ".lock",
                                 std::chrono::milliseconds(paths_.lockTimeoutMs));
}

Status Session::reload() noexcept {
  struct R {
    Status status;
  };
  const R r = guarded<R>([&](R&) {
    if (status_.code != ErrorCode::None && status_.code != ErrorCode::AppinfoInvalid) {
      *this = open(paths_);  // e.g. the file was missing at open
      if (!status_.ok()) throw Failure(status_.code, status_.message);
      return;
    }
    refreshFromDisk();
    status_ = {};
  });
  return r.status;
}

bool isGameType(std::string_view type) noexcept {
  auto equalsIgnoringCase = [&](std::string_view word) {
    return type.size() == word.size() && std::equal(type.begin(), type.end(), word.begin(), [](char a, char b) {
             return std::tolower(static_cast<unsigned char>(a)) == b;
           });
  };
  return equalsIgnoringCase("game") || equalsIgnoringCase("demo");
}

bool isSteamsAppinfo(const fs::path& appinfo) noexcept {
  try {
    std::error_code ec;
    const fs::path steam = defaultAppInfoPath();
    return fs::exists(steam, ec) && fs::exists(appinfo, ec) && fs::equivalent(appinfo, steam, ec);
  } catch (...) {
    return false;
  }
}

fs::path backupDirFor(const fs::path& appinfo) noexcept {
  try {
    if (isSteamsAppinfo(appinfo)) return defaultBackupDir();
  } catch (...) {
    // HOME unset: fall back to next to the file
  }
  const fs::path dir = appinfo.parent_path();
  return dir.empty() ? fs::path(".") : dir;
}

std::string Session::appinfoPath() const noexcept {
  try {
    return paths_.appinfo.string();
  } catch (...) {
    return {};
  }
}

std::string Session::overridesPath() const noexcept {
  try {
    return paths_.overrides.string();
  } catch (...) {
    return {};
  }
}

bool Session::isSteamsOwnFile() const noexcept { return isSteamsAppinfo(paths_.appinfo); }

bool Session::waitForSteamToQuit(int timeoutMs, int quietMs) const noexcept {
  using Clock = std::chrono::steady_clock;
  const auto start = Clock::now();
  auto timedOut = [&] { return timeoutMs >= 0 && Clock::now() - start >= std::chrono::milliseconds(timeoutMs); };
  constexpr auto kPoll = std::chrono::milliseconds(100);
  try {
    while (steamRunning()) {
      if (timedOut()) return false;
      std::this_thread::sleep_for(kPoll);
    }
    // Steam's process is gone; make sure nothing is still writing the file.
    auto snapshot = [&] {
      std::error_code ec;
      const auto size = fs::file_size(paths_.appinfo, ec);
      const auto time = fs::last_write_time(paths_.appinfo, ec);
      return std::pair{ec ? std::uintmax_t(-1) : size, ec ? fs::file_time_type{} : time};
    };
    auto last = snapshot();
    auto quietSince = Clock::now();
    while (Clock::now() - quietSince < std::chrono::milliseconds(quietMs)) {
      if (timedOut()) return false;
      std::this_thread::sleep_for(kPoll);
      if (const auto now = snapshot(); now != last) last = now, quietSince = Clock::now();
    }
    return true;
  } catch (...) {
    return false;
  }
}

bool Session::steamRunning() const noexcept {
  try {
    return isSteamsOwnFile() && isSteamRunning();
  } catch (...) {
    return false;
  }
}

// ---------------------------------------------------------------------------
// Internal helpers that need the session's state. They throw; the public
// functions catch.

namespace {

struct Writer {
  const Paths& paths;
  bool steamsOwnFile;

  void requireSteamStopped() const {
    if (!steamsOwnFile) return;
    bool running = false;
    try {
      running = isSteamRunning();
    } catch (const std::exception& e) {
      throw Failure(ErrorCode::Internal, std::string("cannot check whether Steam is running: ") + e.what());
    }
    if (running)
      throw Failure(ErrorCode::SteamRunning,
                    "Steam is running. Quit Steam completely (Steam > Quit Steam) and try again: "
                    "Steam rewrites appinfo.vdf when it quits, so edits made now would be lost.");
  }

  BackupPolicy backupPolicy() const { return {.dir = backupDirFor(paths.appinfo), .keep = kBackupsKept}; }

  Overrides loadOverrides() const {
    if (paths.overrides.empty()) throw Failure(ErrorCode::OverridesInvalid, "no saved-edits file: HOME is not set");
    return Overrides::load(paths.overrides);
  }

  bool sameAsSaved(const Overrides& o) const {
    std::error_code ec;
    return fs::exists(paths.overrides, ec) && Overrides::load(paths.overrides).toJson() == o.toJson();
  }

  // Write `edited` (if non-null; may only differ from `current` in `appIds`)
  // and `overrides` (if non-null), in the given order. Everything is checked
  // before the first write. On success `current`/`currentBytes` become the
  // written file.
  void commit(AppInfoFile& current, std::vector<std::uint8_t>& currentBytes, const AppInfoFile* edited,
              const std::set<std::uint32_t>& appIds, const Overrides* overrides, bool appinfoFirst, WriteMode mode,
              WriteResult& w) const {
    w.appinfoFirst = appinfoFirst;
    if (!edited && !overrides) {
      w.nothingToDo = true;
      return;
    }

    std::vector<std::uint8_t> bytes;
    if (edited) {
      bytes = edited->serialize();
      try {
        checkEncoding(*edited, bytes);
        checkOnlyAppsChanged(current, *edited, appIds);
      } catch (const std::exception& e) {
        throw Failure(ErrorCode::Internal, std::string("refusing to write: ") + e.what());
      }
    }
    std::string json;
    if (overrides) json = overrides->toJson();

    if (mode == WriteMode::DryRun) {
      w.dryRun = true;
      w.savedOverrides = overrides != nullptr;
      w.wroteAppinfo = edited != nullptr;
      return;
    }

    if (edited) requireSteamStopped();  // only appinfo.vdf is Steam's; the saved edits are ours
    auto writeOverrides = [&] {
      try {
        atomicWrite(paths.overrides, asBytes(json), {.validate = [&](std::span<const std::uint8_t> written) {
                      const std::string text(written.begin(), written.end());
                      if (Overrides::parse(text).toJson() != json)
                        throw std::logic_error("saved-edits file did not read back");
                    }});
      } catch (const std::exception& e) {
        throw Failure(ErrorCode::WriteFailed, "cannot save " + paths.overrides.string() + ": " + e.what());
      }
      w.savedOverrides = true;
    };
    auto writeAppinfo = [&] {
      try {
        w.backup =
            safeReplace(paths.appinfo, bytes,
                        {.validate = [&](std::span<const std::uint8_t> written) { checkEncoding(*edited, written); },
                         .beforeCommit = [&] { requireSteamStopped(); }},
                        backupPolicy());
      } catch (const Failure&) {
        throw;  // Steam started meanwhile
      } catch (const std::exception& e) {
        throw Failure(ErrorCode::WriteFailed, "cannot write " + paths.appinfo.string() + ": " + e.what());
      }
      w.wroteAppinfo = true;
      current = *edited;
      currentBytes = std::move(bytes);
    };

    if (appinfoFirst) {
      if (edited) writeAppinfo();
      if (overrides) writeOverrides();
    } else {
      if (overrides) writeOverrides();
      if (edited) writeAppinfo();
    }
  }
};

}  // namespace

// ---------------------------------------------------------------------------

SetResult Session::setField(std::uint32_t appId, Field field, const std::string& value, WriteMode mode) noexcept {
  return guarded<SetResult>([&](SetResult& r) {
    if (!status_.ok()) throw Failure(status_.code, status_.message);
    const auto lock = lockForWriting(mode);
    refreshFromDisk();
    r.appId = appId;
    if (!file_.find(appId))
      throw Failure(ErrorCode::UnknownApp, "app " + std::to_string(appId) + " is not in appinfo.vdf");
    r.nameBefore = commonString(file_, appId, "name");

    const Writer writer{paths_, isSteamsOwnFile()};
    Overrides all = writer.loadOverrides();

    // Apply just this app's edit (with the new value) through the same logic
    // as applyAll, so originals are recorded the same way. Setting a field
    // cancels a queued restore of that field.
    Overrides one;
    AppOverride& ov = one.apps[appId] = all.apps.contains(appId) ? all.apps.at(appId) : AppOverride{};
    auto& ours = field == Field::Name ? ov.name : ov.sortas;
    auto& replaces = field == Field::Name ? ov.replacesName : ov.replacesSortas;
    // If the file holds an earlier value of ours (the one saved so far, or
    // one a pending edit already replaces), remember it: it's not Valve's, so
    // it must never become the recorded original.
    const auto current = commonString(file_, appId, key(field));
    if (ours && current == *ours && *ours != value)
      replaces = ours;
    else if (!(replaces && current == *replaces && *replaces != value))
      replaces.reset();
    ours = value;
    if (field == Field::Name)
      ov.restoreName = false;
    else
      ov.restoreSortas = false;
    const auto keepReplacesName = ov.replacesName, keepReplacesSortas = ov.replacesSortas;
    // SaveOnly runs on a scratch copy: restores queued for the other field
    // must survive it, so they're set aside and put back.
    const bool keepRestoreName = ov.restoreName, keepRestoreSortas = ov.restoreSortas;
    if (mode == WriteMode::SaveOnly) ov.restoreName = ov.restoreSortas = false;

    AppInfoFile edited = file_;
    const auto report = applyOverrides(edited, one);
    if (report.apps.front().status == ApplyStatus::Failed)
      throw Failure(ErrorCode::EditFailed, "app " + std::to_string(appId) + ": " + report.apps.front().error);
    AppOverride result = one.apps.at(appId);
    if (mode == WriteMode::SaveOnly) {
      result.restoreName = keepRestoreName;
      result.restoreSortas = keepRestoreSortas;
      result.pending = report.fileChanged || keepRestoreName || keepRestoreSortas;
      if (result.pending) result.replacesName = keepReplacesName, result.replacesSortas = keepReplacesSortas;
      r.write.pending = result.pending;
    }
    all.apps[appId] = result;

    r.changes = diffFields(file_, edited, appId);
    r.appendedKeys = appendedKeys(file_, edited);
    const bool saveOverrides = !writer.sameAsSaved(all);
    const bool writeAppinfo = report.fileChanged && mode != WriteMode::SaveOnly;
    writer.commit(file_, bytes_, writeAppinfo ? &edited : nullptr, {appId}, saveOverrides ? &all : nullptr,
                  /*appinfoFirst=*/false, mode, r.write);
  });
}

ApplyResult Session::applyAll(WriteMode mode) noexcept {
  return guarded<ApplyResult>([&](ApplyResult& r) {
    if (!status_.ok()) throw Failure(status_.code, status_.message);
    const Writer writer{paths_, isSteamsOwnFile()};
    std::error_code ec;
    if (paths_.overrides.empty() || !fs::exists(paths_.overrides, ec)) {
      r.noSavedEdits = true;
      return;
    }
    const auto lock = lockForWriting(mode);
    refreshFromDisk();
    Overrides all = writer.loadOverrides();
    AppInfoFile edited = file_;
    const auto report = applyOverrides(edited, all);

    std::set<std::uint32_t> changed;
    for (const auto& a : report.apps) {
      AppliedApp out{.appId = a.appId,
                     .status = a.status,
                     .nameAfter = commonString(edited, a.appId, "name"),
                     .error = a.error,
                     .originalUpdated = a.originalUpdated,
                     .restored = a.restored,
                     .dropped = a.dropped};
      switch (a.status) {
        case ApplyStatus::Applied:
          ++r.applied;
          changed.insert(a.appId);
          out.changes = diffFields(file_, edited, a.appId);
          break;
        case ApplyStatus::AlreadyApplied:
          ++r.alreadyApplied;
          break;
        case ApplyStatus::MissingApp:
          ++r.missing;
          break;
        case ApplyStatus::Failed:
          ++r.failed;
          break;
      }
      if (const auto it = all.apps.find(a.appId); it != all.apps.end()) {
        out.originalName = it->second.originalName;
        out.originalSortas = it->second.originalSortas;
      }
      r.apps.push_back(std::move(out));
    }
    r.appendedKeys = appendedKeys(file_, edited);
    writer.commit(file_, bytes_, report.fileChanged ? &edited : nullptr, changed,
                  report.overridesChanged ? &all : nullptr, /*appinfoFirst=*/false, mode, r.write);
  });
}

OverridesListing Session::listOverrides() const noexcept {
  return guarded<OverridesListing>([&](OverridesListing& r) {
    if (!status_.ok()) throw Failure(status_.code, status_.message);
    std::error_code ec;
    if (paths_.overrides.empty() || !fs::exists(paths_.overrides, ec)) {
      r.noSavedEdits = true;
      return;
    }
    const Overrides all = Writer{paths_, false}.loadOverrides();

    // A dry-run apply on copies: whatever it would change is what Steam replaced.
    AppInfoFile probeFile = file_;
    Overrides probe = all;
    for (const auto& a : applyOverrides(probeFile, probe).apps) {
      const AppOverride& saved = all.apps.at(a.appId);
      OverrideRow row{.appId = a.appId,
                      .state = saved.pending                             ? OverrideState::Pending
                               : a.status == ApplyStatus::AlreadyApplied ? OverrideState::Active
                               : a.status == ApplyStatus::Applied        ? OverrideState::Overwritten
                               : a.status == ApplyStatus::MissingApp     ? OverrideState::MissingApp
                                                                         : OverrideState::Error,
                      .error = a.error,
                      .nameNow = commonString(file_, a.appId, "name"),
                      .sortasNow = commonString(file_, a.appId, "sortas"),
                      .saved = saved};
      r.rows.push_back(std::move(row));
    }
  });
}

namespace {

// remove's work for one app: reverts its fields in `edited` (where the file
// still has our value) and updates its saved edit in `all`. `before` is the
// file as read. Returns true if `edited` changed.
bool revertApp(const AppInfoFile& before, AppInfoFile& edited, Overrides& all, std::uint32_t appId, RevertFields fields,
               WriteMode mode, RemoveResult& r) {
  r.appId = appId;
  const std::string id = std::to_string(appId);
  if (!all.apps.contains(appId)) throw Failure(ErrorCode::NoSavedEdit, "no saved edit for app " + id);
  AppOverride ov = all.apps.at(appId);
  if (fields.name && !fields.sortas && !ov.name)
    throw Failure(ErrorCode::NoSavedEdit, "app " + id + " has no saved name edit");
  if (fields.sortas && !fields.name && !ov.sortas)
    throw Failure(ErrorCode::NoSavedEdit, "app " + id + " has no saved sortas edit");

  r.nameBefore = commonString(before, appId, "name");
  r.appInFile = before.find(appId) != nullptr;
  const bool changed = revertOverride(edited, appId, ov, fields);

  const bool wasPending = ov.pending;
  auto field = [&](Field f, bool selected, std::optional<std::string>& ours, Original& original, bool& restore,
                   std::optional<std::string>& replaces) {
    if (!selected || !ours) return;
    RevertedField out{.field = f,
                      .before = commonString(before, appId, key(f)),
                      .after = commonString(edited, appId, key(f)),
                      .saved = *ours,
                      .original = original.value};
    // With SaveOnly, restoring is queued if it would happen now: the file
    // still has our value and an original is recorded ("no sortas" counts).
    // "Our value" includes an earlier one a pending edit replaces.
    const bool ourValue = out.before == ours || (replaces && out.before == replaces);
    const bool restorable =
        r.appInFile && ourValue && original.recorded && (f == Field::SortAs || original.value.has_value());
    if (mode == WriteMode::SaveOnly && restorable) {
      out.outcome = RevertOutcome::RestorePending;
      out.after = out.before;
      restore = true;
      ov.pending = true;
      r.write.pending = true;
      r.fields.push_back(std::move(out));
      return;
    }
    out.outcome = out.before != out.after   ? RevertOutcome::Restored
                  : !r.appInFile            ? RevertOutcome::Forgotten
                  : !ourValue && wasPending ? RevertOutcome::NeverApplied
                  : !ourValue               ? RevertOutcome::SteamReplaced
                                            : RevertOutcome::OriginalUnknown;
    r.fields.push_back(std::move(out));
    ours.reset();
    original = {};
    restore = false;
    replaces.reset();
  };
  field(Field::Name, fields.name, ov.name, ov.originalName, ov.restoreName, ov.replacesName);
  field(Field::SortAs, fields.sortas, ov.sortas, ov.originalSortas, ov.restoreSortas, ov.replacesSortas);

  if (ov.empty())
    all.apps.erase(appId);
  else
    all.apps[appId] = ov;
  return changed;
}

}  // namespace

RemoveResult Session::remove(std::uint32_t appId, RevertFields fields, WriteMode mode) noexcept {
  return guarded<RemoveResult>([&](RemoveResult& r) {
    if (!status_.ok()) throw Failure(status_.code, status_.message);
    const auto lock = lockForWriting(mode);
    refreshFromDisk();
    const Writer writer{paths_, isSteamsOwnFile()};
    Overrides all = writer.loadOverrides();
    AppInfoFile edited = file_;
    const bool changed = revertApp(file_, edited, all, appId, fields, mode, r);
    const bool writeAppinfo = changed && mode != WriteMode::SaveOnly;
    writer.commit(file_, bytes_, writeAppinfo ? &edited : nullptr, {appId}, &all, /*appinfoFirst=*/true, mode, r.write);
  });
}

RemoveManyResult Session::removeMany(const AppIdList& appIds, WriteMode mode) noexcept {
  return guarded<RemoveManyResult>([&](RemoveManyResult& r) {
    if (!status_.ok()) throw Failure(status_.code, status_.message);
    const std::set<std::uint32_t> ids(appIds.begin(), appIds.end());
    if (ids.empty()) {
      r.write.nothingToDo = true;
      return;
    }
    const auto lock = lockForWriting(mode);
    refreshFromDisk();
    const Writer writer{paths_, isSteamsOwnFile()};
    Overrides all = writer.loadOverrides();
    AppInfoFile edited = file_;
    bool changed = false;
    for (const auto id : ids) {
      RemoveResult one;
      changed |= revertApp(file_, edited, all, id, RevertFields{}, mode, one);
      r.write.pending |= one.write.pending;
      r.apps.push_back(std::move(one));
    }
    // One write (and one backup) for all of them: one backup per app could
    // push the backup from before the restore out of the newest kBackupsKept.
    const bool writeAppinfo = changed && mode != WriteMode::SaveOnly;
    writer.commit(file_, bytes_, writeAppinfo ? &edited : nullptr, ids, &all, /*appinfoFirst=*/true, mode, r.write);
    for (auto& one : r.apps) one.write = r.write;
  });
}

bool Session::knowsLibrary() const noexcept { return !appsOpenedInLibrary(paths_.appinfo).empty(); }

std::vector<GameRow> Session::games() const noexcept {
  return games(listOverrides());  // a broken saved-edits file just means no edit states
}

std::vector<GameRow> Session::games(const OverridesListing& listing) const noexcept {
  try {
    std::vector<GameRow> rows;
    if (!status_.ok()) return rows;
    const auto opened = appsOpenedInLibrary(paths_.appinfo);
    std::unordered_map<std::uint32_t, OverrideState> edits;
    for (const auto& o : listing.rows) edits.emplace(o.appId, o.state);
    rows.reserve(file_.apps.size());
    for (const auto& e : file_.apps) {
      GameRow g{.appId = e.appId,
                .name = commonString(e, "name").value_or(""),
                .sortas = commonString(e, "sortas"),
                .type = commonString(e, "type").value_or("")};
      g.isGame = isGameType(g.type);
      g.openedInLibrary = opened.contains(e.appId);
      if (const auto it = edits.find(e.appId); it != edits.end()) g.hasSavedEdit = true, g.editState = it->second;
      rows.push_back(std::move(g));
    }
    return rows;
  } catch (...) {
    return {};
  }
}

}  // namespace shelfmark
