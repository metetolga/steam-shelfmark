// SPDX-License-Identifier: GPL-3.0-or-later
// shelfmark::Session, the library API: every operation and error code, on
// generated files in a temp directory.
#include <sys/stat.h>
#include <unistd.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>

#include "check.hpp"
#include "fixtures.hpp"
#include "shelfmark/session.hpp"

using namespace appinfo;
using namespace fixtures;
using namespace shelfmark;
namespace fs = std::filesystem;

namespace {

// The API must never throw: Swift can't catch C++ exceptions.
static_assert(noexcept(Session::open(Paths{})));
static_assert(noexcept(Paths::defaults()));
// (Arguments are passed as existing objects: building a std::string from a
// literal at the call site can throw, which isn't the function's doing.)
static_assert(noexcept(std::declval<Session&>().setField(1, Field::Name, std::declval<const std::string&>(),
                                                         WriteMode::Apply)));
static_assert(noexcept(std::declval<Session&>().applyAll(WriteMode::Apply)));
static_assert(noexcept(std::declval<Session&>().remove(1, RevertFields{}, WriteMode::Apply)));
static_assert(noexcept(std::declval<const Session&>().listOverrides()));
static_assert(noexcept(std::declval<const Session&>().games()));
static_assert(noexcept(std::declval<const Session&>().knowsLibrary()));
static_assert(noexcept(std::declval<Session&>().removeMany(std::declval<const AppIdList&>(), WriteMode::Apply)));
static_assert(noexcept(std::declval<const Session&>().games(std::declval<const OverridesListing&>())));
static_assert(noexcept(std::declval<const Session&>().steamRunning()));
static_assert(noexcept(std::declval<const Session&>().appinfoPath()));
static_assert(noexcept(std::declval<const Session&>().overridesPath()));

struct Dir {
  fs::path root;
  Dir() {
    root = fs::temp_directory_path() / ("session_tests-" + std::to_string(::getpid()));
    fs::remove_all(root);
    fs::create_directories(root);
  }
  ~Dir() {
    std::error_code ec;
    fs::permissions(root, fs::perms::owner_all, ec);
    fs::remove_all(root, ec);
  }
  Paths paths(int version = 29) const {
    Paths p{root / "appinfo.vdf", root / "edits" / "overrides.json"};
    writeFile(p.appinfo, makeFile(version));
    fs::remove(p.overrides);
    return p;
  }
};

std::size_t backupsIn(const fs::path& dir) {
  std::size_t n = 0;
  for (const auto& e : fs::directory_iterator(dir)) n += e.path().filename().string().starts_with("appinfo.vdf.bak-");
  return n;
}

void testOpenErrors() {
  Dir d;
  CHECK(Session::open({d.root / "nope.vdf", {}}).status().code == ErrorCode::AppinfoMissing);
  CHECK(Session::open({d.root / "nope.vdf", {}}).status().message.find("no such file") != std::string::npos);
  CHECK(Session::open({d.root, {}}).status().code == ErrorCode::AppinfoUnreadable);  // a directory

  writeFile(d.root / "junk.vdf", std::vector<std::uint8_t>{'h', 'i', '!', '!', 0, 0, 0, 0});
  const auto junk = Session::open({d.root / "junk.vdf", {}});
  CHECK(junk.status().code == ErrorCode::AppinfoInvalid);
  CHECK(junk.status().message.find("unknown appinfo.vdf format") != std::string::npos);

  if (::getuid() != 0) {
    const Paths p = d.paths();
    fs::permissions(p.appinfo, fs::perms::none);
    CHECK(Session::open(p).status().code == ErrorCode::AppinfoUnreadable);
    fs::permissions(p.appinfo, fs::perms::owner_read | fs::perms::owner_write);
  }

  // Operations on a session that failed to open report its error.
  const auto missing = Session::open({d.root / "nope.vdf", d.root / "o.json"});
  Session m = missing;
  CHECK(m.setField(70, Field::Name, "x", WriteMode::Apply).status.code == ErrorCode::AppinfoMissing);
  CHECK(m.applyAll(WriteMode::Apply).status.code == ErrorCode::AppinfoMissing);
  CHECK(m.games().empty());
}

void testSetApplyRemove(int version) {
  Dir d;
  const Paths p = d.paths(version);
  Session s = Session::open(p);
  CHECK(s.status().ok());
  CHECK(!s.isSteamsOwnFile() && !s.steamRunning());

  // Dry run: the result describes the change, nothing is written.
  const auto bytesBefore = readFile(p.appinfo);
  const auto dry = s.setField(220, Field::Name, "HL2 (mine)", WriteMode::DryRun);
  CHECK(dry.status.ok() && dry.write.dryRun && dry.write.savedOverrides && dry.write.wroteAppinfo);
  CHECK(dry.changes.size() == 1 && dry.changes[0].before == "Half-Life 2" && dry.changes[0].after == "HL2 (mine)");
  CHECK(readFile(p.appinfo) == bytesBefore && !fs::exists(p.overrides));

  // Real write: saved, backed up next to the file (not Steam's), and the
  // session now holds the new file.
  const auto set = s.setField(220, Field::Name, "HL2 (mine)", WriteMode::Apply);
  CHECK(set.status.ok() && set.write.savedOverrides && set.write.wroteAppinfo && !set.write.appinfoFirst);
  CHECK(set.nameBefore == "Half-Life 2");
  CHECK(fs::exists(set.write.backup) && set.write.backup.parent_path() == d.root);
  CHECK(*s.file().find(220)->name() == "HL2 (mine)");
  CHECK(readFile(p.appinfo) == s.bytes());

  // Same value again: nothing to do.
  const auto again = s.setField(220, Field::Name, "HL2 (mine)", WriteMode::Apply);
  CHECK(again.status.ok() && again.changes.empty() && again.write.nothingToDo);

  // A sortas on a v29 file appends the key once.
  const auto sort = s.setField(220, Field::SortAs, "AAA", WriteMode::Apply);
  CHECK(sort.status.ok());
  CHECK(sort.appendedKeys == (version >= 29 ? std::vector<std::string>{"sortas"} : std::vector<std::string>{}));
  CHECK(s.setField(70, Field::SortAs, "ZZZ", WriteMode::Apply).appendedKeys.empty());

  // listOverrides / games see both edits as active.
  auto listing = s.listOverrides();
  CHECK(listing.status.ok() && listing.rows.size() == 2);
  for (const auto& row : listing.rows) CHECK(row.state == OverrideState::Active);
  const auto games = s.games();
  CHECK(games.size() == 2);
  for (const auto& g : games) CHECK(g.hasSavedEdit && g.editState == OverrideState::Active && g.sortas);

  // Steam refreshes the file: overwritten, then applyAll restores it.
  writeFile(p.appinfo, makeFile(version));
  s = Session::open(p);
  listing = s.listOverrides();
  for (const auto& row : listing.rows) CHECK(row.state == OverrideState::Overwritten);
  const auto applied = s.applyAll(WriteMode::Apply);
  CHECK(applied.status.ok() && applied.applied == 2 && applied.failed == 0 && applied.write.wroteAppinfo);
  CHECK(*s.file().find(220)->name() == "HL2 (mine)");
  const auto reapplied = s.applyAll(WriteMode::Apply);
  CHECK(reapplied.alreadyApplied == 2 && reapplied.write.nothingToDo);

  // Remove one field, then the rest: appinfo.vdf first, then the edits.
  const auto rmName = s.remove(220, {.name = true, .sortas = false}, WriteMode::Apply);
  CHECK(rmName.status.ok() && rmName.write.appinfoFirst);
  CHECK(rmName.fields.size() == 1 && rmName.fields[0].outcome == RevertOutcome::Restored);
  CHECK(*s.file().find(220)->name() == "Half-Life 2");
  CHECK(s.remove(220, {.name = true, .sortas = false}, WriteMode::Apply).status.code == ErrorCode::NoSavedEdit);
  CHECK(s.remove(220, {}, WriteMode::Apply).status.ok());
  CHECK(s.remove(220, {}, WriteMode::Apply).status.code == ErrorCode::NoSavedEdit);
  CHECK(s.remove(70, {.name = true, .sortas = false}, WriteMode::Apply).status.code == ErrorCode::NoSavedEdit);
}

void testErrors() {
  Dir d;
  const Paths p = d.paths();
  Session s = Session::open(p);

  const auto unknown = s.setField(4242, Field::Name, "x", WriteMode::Apply);
  CHECK(unknown.status.code == ErrorCode::UnknownApp);
  CHECK(unknown.status.message == "app 4242 is not in appinfo.vdf");  // no CLI hints in library messages

  CHECK(s.setField(70, Field::Name, std::string("a\0b", 3), WriteMode::Apply).status.code == ErrorCode::EditFailed);

  fs::create_directories(p.overrides.parent_path());
  std::ofstream(p.overrides) << "not json";
  CHECK(s.setField(70, Field::Name, "x", WriteMode::Apply).status.code == ErrorCode::OverridesInvalid);
  CHECK(s.applyAll(WriteMode::Apply).status.code == ErrorCode::OverridesInvalid);
  CHECK(s.listOverrides().status.code == ErrorCode::OverridesInvalid);
  CHECK(s.games().size() == 2);  // a broken edits file doesn't hide the games
  fs::remove(p.overrides);

  // No edits file: apply and list say so, without an error.
  CHECK(s.applyAll(WriteMode::Apply).status.ok() && s.applyAll(WriteMode::Apply).noSavedEdits);
  CHECK(s.listOverrides().status.ok() && s.listOverrides().noSavedEdits);

  // No HOME: setField needs an edits file path.
  Session noHome = Session::open({p.appinfo, {}});
  CHECK(noHome.setField(70, Field::Name, "x", WriteMode::Apply).status.code == ErrorCode::OverridesInvalid);

  if (::getuid() != 0) {
    // The edits file saves, then appinfo.vdf can't be backed up / written:
    // WriteFailed, and the result says the edits file was saved, so `apply`
    // can finish later.
    fs::permissions(d.root, fs::perms::owner_read | fs::perms::owner_exec);
    const auto failed = s.setField(70, Field::Name, "HL", WriteMode::Apply);
    fs::permissions(d.root, fs::perms::owner_all);
    CHECK(failed.status.code == ErrorCode::WriteFailed);
    CHECK(failed.write.savedOverrides && !failed.write.wroteAppinfo);
    CHECK(*s.file().find(70)->name() == "Half-Life");  // the session still matches the disk
    CHECK(*AppInfoFile::parse(readFile(p.appinfo)).find(70)->name() == "Half-Life");
    const auto finish = s.applyAll(WriteMode::Apply);
    CHECK(finish.status.ok() && finish.applied == 1);
    CHECK(*s.file().find(70)->name() == "HL");
  }
}

void testOpenAt() {
  Dir d;
  const Paths p = d.paths();
  Session s = Session::openAt(p.appinfo.string(), p.overrides.string());
  CHECK(s.status().ok() && s.paths().appinfo == p.appinfo && s.paths().overrides == p.overrides);
  CHECK(s.games().size() == 2);
  // Empty strings mean the defaults.
  CHECK(Session::openAt("", "").paths().appinfo == Paths::defaults().appinfo);
  CHECK(Session::openAt((d.root / "nope.vdf").string(), "").status().code == ErrorCode::AppinfoMissing);
}

void testLocking() {
  using namespace std::chrono_literals;
  Dir d;
  Paths p = d.paths();
  p.lockTimeoutMs = 100;
  Session s = Session::open(p);
  {
    // Another process holds the lock: writes give up with Busy, a dry run
    // doesn't need the lock.
    FileLock other(p.overrides.parent_path() / ".lock", 0ms);
    const auto busy = s.setField(70, Field::Name, "x", WriteMode::Apply);
    CHECK(busy.status.code == ErrorCode::Busy);
    CHECK(!fs::exists(p.overrides));
    CHECK(s.applyAll(WriteMode::Apply).status.ok());  // no saved edits yet: nothing to lock
    CHECK(s.setField(70, Field::Name, "x", WriteMode::DryRun).status.ok());
  }
  CHECK(s.setField(70, Field::Name, "x", WriteMode::Apply).status.ok());
  {
    FileLock other(p.overrides.parent_path() / ".lock", 0ms);
    CHECK(s.applyAll(WriteMode::Apply).status.code == ErrorCode::Busy);
    CHECK(s.remove(70, {}, WriteMode::Apply).status.code == ErrorCode::Busy);
  }
}

void testStaleSession() {
  // Two sessions opened on the same files (the app, and a CLI run). B
  // writes; A, still holding the old file, must not undo B's change.
  Dir d;
  const Paths p = d.paths();
  Session a = Session::open(p);
  Session b = Session::open(p);
  CHECK(b.setField(70, Field::Name, "from B", WriteMode::Apply).status.ok());
  CHECK(a.setField(220, Field::Name, "from A", WriteMode::Apply).status.ok());
  const auto disk = AppInfoFile::parse(readFile(p.appinfo));
  CHECK(*disk.find(70)->name() == "from B");
  CHECK(*disk.find(220)->name() == "from A");
  CHECK(*a.file().find(70)->name() == "from B");  // A picked up B's write
  const auto saved = a.listOverrides();
  CHECK(saved.rows.size() == 2);

  // reload(): an outside change (Steam quitting) shows up after reload.
  writeFile(p.appinfo, makeFile(29));
  CHECK(*a.file().find(70)->name() == "from B");
  CHECK(a.reload().ok());
  CHECK(*a.file().find(70)->name() == "Half-Life");
  CHECK(a.listOverrides().rows[0].state == OverrideState::Overwritten);

  // A session opened while the file was missing recovers with reload().
  const Paths later{d.root / "later.vdf", p.overrides};
  Session c = Session::open(later);
  CHECK(c.status().code == ErrorCode::AppinfoMissing);
  CHECK(c.reload().code == ErrorCode::AppinfoMissing);
  writeFile(later.appinfo, makeFile(29));
  CHECK(c.reload().ok() && c.status().ok() && c.games().size() == 2);
  // A file that turned invalid is reported, and the session keeps the last good one.
  writeFile(later.appinfo, std::vector<std::uint8_t>{1, 2, 3});
  CHECK(c.reload().code == ErrorCode::AppinfoInvalid);
  CHECK(c.games().size() == 2);
}

void testSaveOnly() {
  Dir d;
  const Paths p = d.paths();
  const auto pristine = readFile(p.appinfo);
  Session s = Session::open(p);

  // Saved as pending: appinfo.vdf untouched, on disk and in the session.
  const auto set = s.setField(220, Field::Name, "HL2 (mine)", WriteMode::SaveOnly);
  CHECK(set.status.ok() && set.write.savedOverrides && !set.write.wroteAppinfo && set.write.pending);
  CHECK(set.changes.size() == 1);  // what will change when applied
  CHECK(readFile(p.appinfo) == pristine && *s.file().find(220)->name() == "Half-Life 2");
  CHECK(s.listOverrides().rows.at(0).state == OverrideState::Pending);
  CHECK(s.listOverrides().rows.at(0).saved.originalName.value == "Half-Life 2");  // recorded already
  for (const auto& g : s.games())
    if (g.appId == 220) CHECK(g.hasSavedEdit && g.editState == OverrideState::Pending);

  // A value the file already has isn't pending.
  const auto same = s.setField(70, Field::Name, "Half-Life", WriteMode::SaveOnly);
  CHECK(same.status.ok() && !same.write.pending);

  // apply puts it in and clears pending.
  const auto applied = s.applyAll(WriteMode::Apply);
  CHECK(applied.status.ok() && applied.applied == 1 && applied.write.wroteAppinfo);
  CHECK(*s.file().find(220)->name() == "HL2 (mine)");
  for (const auto& row : s.listOverrides().rows) CHECK(row.state == OverrideState::Active);

  // Queued restore, which survives a later save-only edit of the other field.
  CHECK(s.setField(220, Field::SortAs, "AAA", WriteMode::Apply).status.ok());
  const auto rm = s.remove(220, {.name = false, .sortas = true}, WriteMode::SaveOnly);
  CHECK(rm.status.ok() && rm.write.pending && !rm.write.wroteAppinfo);
  CHECK(rm.fields.size() == 1 && rm.fields[0].outcome == RevertOutcome::RestorePending);
  CHECK(!rm.fields[0].original.has_value());  // the original was "no sortas"
  CHECK(s.setField(220, Field::Name, "HL2 v2", WriteMode::SaveOnly).status.ok());
  auto row = s.listOverrides().rows;
  const auto& saved = row.back().saved;  // app 220 sorts after 70
  CHECK(saved.restoreSortas && saved.pending && saved.name == "HL2 v2");
  CHECK(s.file().find(220)->data.findPath({"appinfo", "common", "sortas"}) != nullptr);  // not yet
  CHECK(s.applyAll(WriteMode::Apply).status.ok());
  CHECK(s.file().find(220)->data.findPath({"appinfo", "common", "sortas"}) == nullptr);
  CHECK(*s.file().find(220)->name() == "HL2 v2");

  // Removing an edit that was never applied just drops it.
  CHECK(s.setField(70, Field::SortAs, "never", WriteMode::SaveOnly).status.ok());
  const auto never = s.remove(70, {.name = false, .sortas = true}, WriteMode::Apply);
  CHECK(never.status.ok() && never.fields.at(0).outcome == RevertOutcome::NeverApplied);
  CHECK(!never.write.wroteAppinfo);
}

// Changing a field we already edited: the file holds our earlier value, which
// must never be taken for Valve's (recorded as the original). Reported from
// the app's manual test: sortas "ZZZ " then "ZZZ Baldur's Gate 3" recorded
// "ZZZ " as the original.
void testEditingOurOwnEdit() {
  auto sortas = [](const Session& s, std::uint32_t id) {
    const auto* n = s.file().find(id)->data.findPath({"appinfo", "common", "sortas"});
    return n ? std::optional<std::string>(n->value) : std::nullopt;
  };
  auto savedFor = [](const Session& s, std::uint32_t id) {
    for (const auto& row : s.listOverrides().rows)
      if (row.appId == id) return row.saved;
    throw std::logic_error("no saved edit");
  };
  Dir d;
  const Paths p = d.paths();
  Session s = Session::open(p);

  // Steam quit: both edits go straight in.
  CHECK(s.setField(220, Field::SortAs, "ZZZ ", WriteMode::Apply).status.ok());
  CHECK(s.setField(220, Field::SortAs, "ZZZ HL2", WriteMode::Apply).status.ok());
  CHECK(savedFor(s, 220).originalSortas.recorded && !savedFor(s, 220).originalSortas.value);
  CHECK(s.setField(220, Field::Name, "A", WriteMode::Apply).status.ok());
  CHECK(s.setField(220, Field::Name, "B", WriteMode::Apply).status.ok());
  CHECK(savedFor(s, 220).originalName.value == "Half-Life 2");
  CHECK(s.remove(220, {}, WriteMode::Apply).status.ok());
  CHECK(!sortas(s, 220) && *s.file().find(220)->name() == "Half-Life 2");

  // Steam running: the second edit is pending while the file keeps the first.
  CHECK(s.setField(70, Field::SortAs, "ZZZ ", WriteMode::Apply).status.ok());
  CHECK(s.setField(70, Field::SortAs, "ZZZ HL", WriteMode::SaveOnly).status.ok());
  CHECK(savedFor(s, 70).pending && savedFor(s, 70).replacesSortas == "ZZZ ");
  CHECK(!savedFor(s, 70).originalSortas.value);
  // A third value while still pending: the file still has the first.
  CHECK(s.setField(70, Field::SortAs, "ZZZ HL1", WriteMode::SaveOnly).status.ok());
  CHECK(savedFor(s, 70).replacesSortas == "ZZZ ");
  CHECK(s.applyAll(WriteMode::Apply).status.ok());
  CHECK(sortas(s, 70) == "ZZZ HL1");
  CHECK(!savedFor(s, 70).originalSortas.value && !savedFor(s, 70).replacesSortas && !savedFor(s, 70).pending);

  // Restore queued while a replacement is pending: the original comes back.
  CHECK(s.setField(70, Field::SortAs, "ZZZ again", WriteMode::SaveOnly).status.ok());
  const auto rm = s.remove(70, {}, WriteMode::SaveOnly);
  CHECK(rm.status.ok() && rm.fields.at(0).outcome == RevertOutcome::RestorePending);
  CHECK(s.applyAll(WriteMode::Apply).status.ok());
  CHECK(!sortas(s, 70) && s.listOverrides().rows.empty());

  // Removing right away (Steam quit) while a replacement is pending.
  CHECK(s.setField(70, Field::Name, "One", WriteMode::Apply).status.ok());
  CHECK(s.setField(70, Field::Name, "Two", WriteMode::SaveOnly).status.ok());
  const auto now = s.remove(70, {}, WriteMode::Apply);
  CHECK(now.status.ok() && now.fields.at(0).outcome == RevertOutcome::Restored);
  CHECK(*s.file().find(70)->name() == "Half-Life" && s.listOverrides().rows.empty());

  // Setting the pending value back to what the file has: nothing pending.
  CHECK(s.setField(70, Field::Name, "One", WriteMode::Apply).status.ok());
  CHECK(s.setField(70, Field::Name, "Two", WriteMode::SaveOnly).status.ok());
  CHECK(s.setField(70, Field::Name, "One", WriteMode::SaveOnly).status.ok());
  CHECK(!savedFor(s, 70).pending && !savedFor(s, 70).replacesName);
  CHECK(savedFor(s, 70).originalName.value == "Half-Life");
}

void testGames() {
  for (const char* yes : {"game", "Game", "GAME", "demo", "Demo"}) CHECK(isGameType(yes));
  for (const char* no : {"Tool", "Config", "DLC", "Application", "", "games", "gam", "demos", "game "})
    CHECK(!isGameType(no));

  Dir d;
  const fs::path vdf = d.root / "mixed.vdf";
  writeFile(vdf, makeMixedFile(29));
  const Session s = Session::open({vdf, d.root / "o.json"});
  std::vector<std::uint32_t> games;
  for (const auto& g : s.games())
    if (g.isGame) games.push_back(g.appId);
  CHECK(games == (std::vector<std::uint32_t>{70, 220, 380}));
  CHECK(s.games().front().type == "Tool" && !s.games().front().isGame);

  // Edit states, with and without a listing passed in.
  Session w = Session::open({vdf, d.root / "o.json"});
  CHECK(w.setField(220, Field::SortAs, "A", WriteMode::Apply).status.ok());
  CHECK(w.setField(70, Field::Name, "B", WriteMode::SaveOnly).status.ok());
  for (const auto& rows : {w.games(), w.games(w.listOverrides())}) {
    CHECK(rows.size() == 4);
    for (const auto& g : rows) {
      CHECK(g.hasSavedEdit == (g.appId == 70 || g.appId == 220));
      if (g.appId == 220) CHECK(g.editState == OverrideState::Active && g.sortas == "A");
      if (g.appId == 70) CHECK(g.editState == OverrideState::Pending && g.name == "Half-Life");
    }
  }
}

// Steam's library: which apps have a page cache under userdata/*/config/librarycache.
void testLibrary() {
  Dir d;
  const fs::path steam = d.root / "Steam";
  const fs::path vdf = steam / "appcache" / "appinfo.vdf";
  fs::create_directories(vdf.parent_path());
  writeFile(vdf, makeMixedFile(29));
  const Session s = Session::open({vdf, d.root / "o.json"});
  CHECK(!s.knowsLibrary() && appsOpenedInLibrary(vdf).empty());  // no userdata yet
  for (const auto& g : s.games()) CHECK(!g.openedInLibrary);

  auto touch = [](const fs::path& p) {
    fs::create_directories(p.parent_path());
    writeFile(p, {});
  };
  touch(steam / "userdata" / "111" / "config" / "librarycache" / "70.json");
  touch(steam / "userdata" / "111" / "config" / "librarycache" / "abc.json");    // not an app id
  touch(steam / "userdata" / "111" / "config" / "librarycache" / "0.json");      // not an app id
  touch(steam / "userdata" / "111" / "config" / "librarycache" / "380.txt");     // not .json
  touch(steam / "userdata" / "111" / "config" / "librarycache" / "12x.json");    // not a number
  touch(steam / "userdata" / "222" / "config" / "librarycache" / "7.json");      // a second account
  fs::create_directories(steam / "userdata" / "333");                            // an account without one
  CHECK(appsOpenedInLibrary(vdf) == (std::set<std::uint32_t>{7, 70}));
  CHECK(s.knowsLibrary());
  std::vector<std::uint32_t> opened;
  for (const auto& g : s.games())
    if (g.openedInLibrary) opened.push_back(g.appId);
  CHECK(opened == (std::vector<std::uint32_t>{7, 70}));

  // Only for <Steam>/appcache/appinfo.vdf: a copy elsewhere knows no library.
  const fs::path copy = d.root / "appinfo.vdf";
  fs::copy_file(vdf, copy);
  CHECK(appsOpenedInLibrary(copy).empty() && !Session::open({copy, d.root / "o.json"}).knowsLibrary());
}

// Restoring several apps: one write, one backup.
void testRemoveMany() {
  Dir d;
  const fs::path vdf = d.root / "appinfo.vdf";  // backupsIn counts "appinfo.vdf.bak-*"
  writeFile(vdf, makeMixedFile(29));
  const auto pristine = readFile(vdf);
  Session s = Session::open({vdf, d.root / "o.json"});
  CHECK(s.setField(70, Field::Name, "A", WriteMode::Apply).status.ok());
  CHECK(s.setField(220, Field::SortAs, "B", WriteMode::Apply).status.ok());
  CHECK(s.setField(380, Field::Name, "C", WriteMode::Apply).status.ok());
  const auto backups = backupsIn(d.root);

  // An app without a saved edit fails the whole call; nothing is written.
  const auto bad = s.removeMany({70, 7}, WriteMode::Apply);
  CHECK(bad.status.code == ErrorCode::NoSavedEdit && bad.status.message.find("app 7") != std::string::npos);
  CHECK(backupsIn(d.root) == backups && s.listOverrides().rows.size() == 3);

  // Save-only (Steam running): all queued, appinfo.vdf untouched.
  const auto queued = s.removeMany({220, 70}, WriteMode::SaveOnly);
  CHECK(queued.status.ok() && queued.write.pending && !queued.write.wroteAppinfo);
  CHECK(queued.apps.size() == 2 && queued.apps[0].appId == 70 && queued.apps[1].appId == 220);
  CHECK(queued.apps[0].fields.at(0).outcome == RevertOutcome::RestorePending);
  CHECK(backupsIn(d.root) == backups);

  // Now for real, duplicates ignored: one backup for all three.
  const auto all = s.removeMany({380, 70, 220, 70}, WriteMode::Apply);
  CHECK(all.status.ok() && all.write.wroteAppinfo && all.apps.size() == 3);
  CHECK(backupsIn(d.root) == backups + 1);
  for (const auto& a : all.apps) CHECK(a.fields.at(0).outcome == RevertOutcome::Restored && a.write.wroteAppinfo);
  CHECK(s.listOverrides().rows.empty());
  // Back to the original bytes, except the "sortas" key left in the string table.
  CHECK(*s.file().find(70)->name() == "Half-Life" && *s.file().find(380)->name() == "HL2 Episode One Demo");
  CHECK(s.file().find(220)->data.findPath({"appinfo", "common", "sortas"}) == nullptr);
  CHECK(readFile(vdf) != pristine);  // the string table keeps "sortas"

  CHECK(s.removeMany({}, WriteMode::Apply).write.nothingToDo);
}

void testWaitForSteamToQuit() {
  using Clock = std::chrono::steady_clock;
  using namespace std::chrono_literals;
  Dir d;
  const Paths p = d.paths();
  const Session s = Session::open(p);
  auto ms = [](Clock::duration t) { return std::chrono::duration_cast<std::chrono::milliseconds>(t).count(); };

  // Not Steam's file and nothing writing it: returns after the quiet time.
  auto start = Clock::now();
  CHECK(s.waitForSteamToQuit(3000, 200));
  CHECK(ms(Clock::now() - start) >= 200 && ms(Clock::now() - start) < 2000);

  // Something keeps writing the file for 600 ms: it waits until that stops.
  auto writeFor = [&](std::chrono::milliseconds total) {
    return std::thread([=] {
      const auto end = Clock::now() + total;
      for (int i = 0; Clock::now() < end; ++i) {
        std::ofstream(p.appinfo, std::ios::app) << char(i);
        std::this_thread::sleep_for(50ms);
      }
    });
  };
  auto writer = writeFor(600ms);
  start = Clock::now();
  CHECK(s.waitForSteamToQuit(5000, 300));
  CHECK(ms(Clock::now() - start) >= 800);
  writer.join();

  // ...and gives up when the timeout comes first.
  writer = writeFor(1500ms);
  CHECK(!s.waitForSteamToQuit(500, 300));
  writer.join();
}

void testBackupPolicy() {
  Dir d;
  CHECK(backupDirFor(d.root / "appinfo.vdf") == d.root);  // not Steam's file: next to it
  CHECK(!isSteamsAppinfo(d.root / "appinfo.vdf"));
  const Paths p = d.paths();
  Session s = Session::open(p);
  for (int i = 0; i < 12; ++i) CHECK(s.setField(70, Field::Name, "HL " + std::to_string(i), WriteMode::Apply).status.ok());
  CHECK(backupsIn(d.root) == kBackupsKept);
}

}  // namespace

int main() {
  testOpenErrors();
  for (int v : {27, 28, 29}) testSetApplyRemove(v);
  testErrors();
  testOpenAt();
  testLocking();
  testStaleSession();
  testSaveOnly();
  testEditingOurOwnEdit();
  testGames();
  testLibrary();
  testRemoveMany();
  testWaitForSteamToQuit();
  testBackupPolicy();
  return testResult();
}
