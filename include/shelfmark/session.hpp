// SPDX-License-Identifier: GPL-3.0-or-later
// The library API that front ends (the CLI, the macOS app) use: load Steam's
// appinfo.vdf and the saved edits, change them, and write both back safely.
//
// Every public function is noexcept and reports failure through a Status: the
// Swift app calls this through C++ interop, and Swift can't catch C++
// exceptions. Types are kept plain (strings, vectors, optionals, enums) for
// the same reason.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "appinfo/appinfo.hpp"
#include "shelfmark/apply.hpp"
#include "shelfmark/io.hpp"

namespace shelfmark {

enum class ErrorCode {
  None,
  SteamRunning,       // a write was refused because Steam is running
  AppinfoMissing,     // appinfo.vdf doesn't exist
  AppinfoUnreadable,  // exists but can't be read (permissions, a directory, ...)
  AppinfoInvalid,     // not an appinfo.vdf this library understands
  OverridesInvalid,   // the saved-edits file can't be parsed
  UnknownApp,         // the app id isn't in appinfo.vdf
  NoSavedEdit,        // remove: nothing saved for this app / field
  EditFailed,         // the app's data can't take the edit
  WriteFailed,        // writing a file failed
  Busy,               // another process is changing the saved edits (the lock wasn't free in time)
  Internal,           // a bug: a check that should never fail did
};

struct Status {
  ErrorCode code = ErrorCode::None;
  std::string message;  // for people; empty when ok
  bool ok() const { return code == ErrorCode::None; }
};

struct Paths {
  std::filesystem::path appinfo;    // Steam's appinfo.vdf, or another copy
  std::filesystem::path overrides;  // the saved-edits file
  // Writes take an exclusive lock on "<overrides dir>/.lock" so the app and
  // the CLI never interleave; this is how long to wait for it.
  int lockTimeoutMs = 5000;
  // Steam's appinfo.vdf and our default saved-edits file. If HOME is unset,
  // `overrides` is empty and operations that need it fail with a Status.
  static Paths defaults() noexcept;
};

enum class Field { Name, SortAs };

enum class WriteMode {
  Apply,     // write the saved edits and appinfo.vdf
  DryRun,    // compute and check everything, write nothing
  SaveOnly,  // write only the saved edits, marked pending; allowed while Steam runs.
             // `apply` (applyAll) puts them into appinfo.vdf later.
};

// What was written (or, in a dry run, would be), in the order it happened.
struct WriteResult {
  bool nothingToDo = false;  // no file needed changing
  bool dryRun = false;
  bool savedOverrides = false;
  bool wroteAppinfo = false;
  bool appinfoFirst = false;  // remove writes appinfo.vdf before the saved edits
  bool pending = false;       // SaveOnly: the edit is saved but not in appinfo.vdf yet
  std::filesystem::path backup;
};

// One field of one app in appinfo.vdf, before and after (nullopt: absent).
struct FieldChange {
  Field field = Field::Name;
  std::optional<std::string> before, after;
};

struct SetResult {
  Status status;
  std::uint32_t appId = 0;
  std::optional<std::string> nameBefore;  // the app's name before the edit, for display
  std::vector<FieldChange> changes;       // empty: appinfo.vdf already had the value
  std::vector<std::string> appendedKeys;  // string-table keys added
  WriteResult write;
};

struct AppliedApp {
  std::uint32_t appId = 0;
  ApplyStatus status = ApplyStatus::AlreadyApplied;
  std::optional<std::string> nameAfter;
  std::vector<FieldChange> changes;
  std::string error;  // for ApplyStatus::Failed
  bool originalUpdated = false;
  bool restored = false;                  // a queued restore was carried out
  bool dropped = false;                   // ...and nothing was left of the saved edit
  Original originalName, originalSortas;  // as recorded after this apply
};

struct ApplyResult {
  Status status;
  bool noSavedEdits = false;  // the saved-edits file doesn't exist
  std::vector<AppliedApp> apps;
  std::size_t applied = 0, alreadyApplied = 0, missing = 0, failed = 0;
  std::vector<std::string> appendedKeys;
  WriteResult write;
};

enum class OverrideState {
  Pending,      // saved with SaveOnly, not in appinfo.vdf yet (run apply once Steam is quit)
  Active,       // appinfo.vdf has every saved value
  Overwritten,  // Steam replaced at least one (run apply)
  MissingApp,   // the app isn't in appinfo.vdf
  Error,        // the edit can't be applied (see `error`)
};

// One saved edit, compared with appinfo.vdf.
struct OverrideRow {
  std::uint32_t appId = 0;
  OverrideState state = OverrideState::Active;
  std::string error;
  std::optional<std::string> nameNow, sortasNow;  // in appinfo.vdf now
  AppOverride saved;                              // the saved edit, with originals
};

struct OverridesListing {
  Status status;
  bool noSavedEdits = false;  // the saved-edits file doesn't exist
  std::vector<OverrideRow> rows;
};

enum class RevertOutcome {
  Restored,         // the original is back in appinfo.vdf
  SteamReplaced,    // appinfo.vdf no longer had our value; left as is
  OriginalUnknown,  // no original recorded; left as is
  Forgotten,        // the app isn't in appinfo.vdf; only the saved edit is dropped
  RestorePending,   // SaveOnly: the original is put back on the next apply
  NeverApplied,     // the edit was still pending, never in appinfo.vdf: just dropped
};

struct RevertedField {
  Field field = Field::Name;
  RevertOutcome outcome = RevertOutcome::Restored;
  std::optional<std::string> before, after;  // in appinfo.vdf
  std::string saved;                         // the value we had saved
  std::optional<std::string> original;       // the recorded original (RestorePending: what comes back)
};

struct RemoveResult {
  Status status;
  std::uint32_t appId = 0;
  std::optional<std::string> nameBefore;
  bool appInFile = true;
  std::vector<RevertedField> fields;
  WriteResult write;
};

// A list of app ids (a named type, so Swift can build one).
using AppIdList = std::vector<std::uint32_t>;

struct RemoveManyResult {
  Status status;
  std::vector<RemoveResult> apps;  // in app-id order; each carries the shared `write`
  WriteResult write;
};

// Is appinfo/common/type a game ("game" or "demo", any case)? Everything else
// in appinfo.vdf (tools, configs, DLC, applications) is filtered out by default.
bool isGameType(std::string_view type) noexcept;

// A row of the game list.
struct GameRow {
  std::uint32_t appId = 0;
  std::string name;
  std::optional<std::string> sortas;
  std::string type;     // appinfo/common/type as stored ("Game", "game", "Tool", ...)
  bool isGame = false;  // isGameType(type)
  bool hasSavedEdit = false;
  OverrideState editState = OverrideState::Active;  // meaningful if hasSavedEdit
  bool openedInLibrary = false;                     // see appsOpenedInLibrary (io.hpp)
};

inline constexpr std::size_t kBackupsKept = 10;

// Is `appinfo` Steam's own appinfo.vdf (not a copy)?
bool isSteamsAppinfo(const std::filesystem::path& appinfo) noexcept;
// Where backups of `appinfo` go: our folder for Steam's own file, next to
// the file otherwise, so the two never mix. The newest kBackupsKept are kept.
std::filesystem::path backupDirFor(const std::filesystem::path& appinfo) noexcept;

class Session {
 public:
  // Read appinfo.vdf. Check status() before using the session; the saved
  // edits are read fresh by each operation.
  static Session open(const Paths& paths) noexcept;
  // The same with plain strings (easier from Swift). An empty string means
  // the default path.
  static Session openAt(const std::string& appinfoPath, const std::string& overridesPath) noexcept;

  // By value: Swift doesn't import methods that return references into the object.
  Status status() const { return status_; }
  const Paths& paths() const { return paths_; }
  // The same as strings, for Swift (paths() returns a reference).
  std::string appinfoPath() const noexcept;
  std::string overridesPath() const noexcept;

  // Re-read appinfo.vdf if it changed on disk (Steam quit, or another
  // process wrote it). Every write operation does this itself, under the lock.
  Status reload() noexcept;

  // Wait until Steam has quit, then until appinfo.vdf has stopped changing
  // (same size and modification time for `quietMs`): Steam writes the file as
  // it quits. Returns false if `timeoutMs` passed first (negative: no limit).
  // For a file that isn't Steam's own, only the second part applies.
  bool waitForSteamToQuit(int timeoutMs, int quietMs = 1000) const noexcept;

  // Is `paths().appinfo` Steam's own file, and is Steam running?
  bool isSteamsOwnFile() const noexcept;
  bool steamRunning() const noexcept;  // only true for Steam's own file

  // Save the value as the app's edit and write it into appinfo.vdf (or, with
  // SaveOnly, save it as pending).
  SetResult setField(std::uint32_t appId, Field field, const std::string& value, WriteMode mode) noexcept;
  // Write every saved edit into appinfo.vdf.
  ApplyResult applyAll(WriteMode mode) noexcept;
  // Restore recorded originals where appinfo.vdf still has our value, and drop
  // the edit. With SaveOnly, restoring is queued for the next apply instead.
  RemoveResult remove(std::uint32_t appId, RevertFields fields, WriteMode mode) noexcept;
  // remove (all fields) for several apps in one write and one backup. All or
  // nothing: an app without a saved edit fails the whole call.
  RemoveManyResult removeMany(const AppIdList& appIds, WriteMode mode) noexcept;

  OverridesListing listOverrides() const noexcept;
  std::vector<GameRow> games() const noexcept;
  // The same with a listing the caller already has (listOverrides() reads the
  // saved edits and does a dry-run apply; the app needs both, so it calls it once).
  std::vector<GameRow> games(const OverridesListing& listing) const noexcept;
  // Did appsOpenedInLibrary find anything (Steam's own folder layout, with
  // library data)? If not, front ends fall back to the game-type filter.
  bool knowsLibrary() const noexcept;

  // For the CLI's read-only commands. Valid only if status().ok().
  const appinfo::AppInfoFile& file() const { return file_; }
  const std::vector<std::uint8_t>& bytes() const { return bytes_; }

 private:
  void refreshFromDisk();                                        // throws
  std::optional<FileLock> lockForWriting(WriteMode mode) const;  // throws LockBusy

  Status status_;
  Paths paths_;
  std::vector<std::uint8_t> bytes_;
  appinfo::AppInfoFile file_;
};

}  // namespace shelfmark
