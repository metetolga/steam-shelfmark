// SPDX-License-Identifier: GPL-3.0-or-later
#include "edit.hpp"

#include <unistd.h>

#include <cerrno>
#include <charconv>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <optional>
#include <set>
#include <stdexcept>

#include "shelfmark/io.hpp"
#include "shelfmark/overrides.hpp"

namespace fs = std::filesystem;
using namespace appinfo;
using namespace shelfmark;

namespace cli {
namespace {

bool isSteamsOwnFile(const fs::path& p) {
  const fs::path steam = defaultAppInfoPath();
  return fs::exists(steam) && fs::exists(p) && fs::equivalent(p, steam);
}

void requireSteamStopped(const fs::path& appinfoPath) {
  if (isSteamsOwnFile(appinfoPath) && isSteamRunning())
    throw std::runtime_error(
        "Steam is running. Quit Steam completely (Steam > Quit Steam) and try again: "
        "Steam rewrites appinfo.vdf when it quits, so edits made now would be lost.");
}


// Steam's own file is backed up into our folder; a file given with -f next
// to itself, so the two never mix.
BackupPolicy backupPolicy(const fs::path& appinfoPath) {
  if (isSteamsOwnFile(appinfoPath)) return {.dir = defaultBackupDir(), .keep = kBackupsKept};
  return {.dir = appinfoPath.parent_path().empty() ? fs::path(".") : appinfoPath.parent_path(), .keep = kBackupsKept};
}

std::optional<std::string> commonString(const AppInfoFile& f, std::uint32_t id, std::string_view key) {
  const AppEntry* e = f.find(id);
  const KvNode* n = e ? e->data.findPath({"appinfo", "common", key}) : nullptr;
  if (n && n->type == KvType::String) return n->value;
  return std::nullopt;
}

std::string show(const std::optional<std::string>& s) { return s ? "\"" + *s + "\"" : "none"; }
std::string show(const Original& o) { return o.recorded ? show(o.value) : "not recorded"; }

std::string appLabel(const AppInfoFile& f, std::uint32_t id) {
  const auto name = commonString(f, id, "name");
  return std::to_string(id) + (name ? " (" + *name + ")" : "");
}

// "  name:   "A" -> "B"" for each field that differs between the two files.
void printChanges(const AppInfoFile& before, const AppInfoFile& after, std::uint32_t id) {
  for (const char* key : {"name", "sortas"}) {
    const auto b = commonString(before, id, key), a = commonString(after, id, key);
    if (b != a)
      std::cout << "  " << std::left << std::setw(8) << (std::string(key) + ":") << show(b) << " -> " << show(a)
                << "\n";
  }
}

void printTableGrowth(const AppInfoFile& before, const AppInfoFile& after) {
  if (after.stringTable.size() == before.stringTable.size()) return;
  std::cout << "string table: " << before.stringTable.size() << " -> " << after.stringTable.size()
            << " keys (appended:";
  for (std::size_t i = before.stringTable.size(); i < after.stringTable.size(); ++i)
    std::cout << " \"" << after.stringTable[i] << "\"";
  std::cout << ")\n";
}

bool sameAsSaved(const fs::path& path, const Overrides& o) {
  return fs::exists(path) && Overrides::load(path).toJson() == o.toJson();
}

std::span<const std::uint8_t> asBytes(const std::string& s) {
  return {reinterpret_cast<const std::uint8_t*>(s.data()), s.size()};
}

enum class Order {
  OverridesFirst,  // set/apply: a failure in between leaves the edit saved, so `apply` finishes it
  AppinfoFirst,    // remove: a failure in between leaves the edit saved, so nothing is forgotten
};

// Write what changed: `edited` (if non-null) to appinfo.vdf, touching only
// `appIds`, and `overrides` (if non-null) to the overrides file. Everything is
// checked before the first write; nothing is written in a dry run.
void commit(const Context& ctx, const AppInfoFile* edited, const std::set<std::uint32_t>& appIds,
            const Overrides* overrides, Order order) {
  if (!edited && !overrides) {
    std::cout << "nothing to do\n";
    return;
  }

  std::vector<std::uint8_t> bytes;
  if (edited) {
    bytes = edited->serialize();
    checkEncoding(*edited, bytes);
    checkOnlyAppsChanged(ctx.file, *edited, appIds);
  }
  std::string json;
  if (overrides) json = overrides->toJson();

  if (ctx.dryRun) {
    if (overrides) std::cout << "dry run: would save " << ctx.overridesPath.string() << "\n";
    if (edited) std::cout << "dry run: would write " << ctx.appinfoPath.string() << "\n";
    return;
  }

  requireSteamStopped(ctx.appinfoPath);
  auto writeOverrides = [&] {
    atomicWrite(ctx.overridesPath, asBytes(json), {.validate = [&](std::span<const std::uint8_t> written) {
                  const std::string text(written.begin(), written.end());
                  if (Overrides::parse(text).toJson() != json) throw std::logic_error("overrides file did not read back");
                }});
    std::cout << "saved " << ctx.overridesPath.string() << "\n";
  };
  auto writeAppinfo = [&] {
    const fs::path backup =
        safeReplace(ctx.appinfoPath, bytes,
                    {.validate = [&](std::span<const std::uint8_t> written) { checkEncoding(*edited, written); },
                     .beforeCommit = [&] { requireSteamStopped(ctx.appinfoPath); }},
                    backupPolicy(ctx.appinfoPath));
    std::cout << "backup " << backup.string() << "\n"
              << "wrote " << ctx.appinfoPath.string() << "\n";
  };

  if (order == Order::OverridesFirst) {
    if (overrides) writeOverrides();
    if (edited) writeAppinfo();
  } else {
    if (edited) writeAppinfo();
    if (overrides) writeOverrides();
  }
}

const char* statusWord(ApplyStatus s) {
  switch (s) {
    case ApplyStatus::Applied: return "applied";
    case ApplyStatus::AlreadyApplied: return "already in effect";
    case ApplyStatus::MissingApp: return "not in appinfo.vdf (kept)";
    case ApplyStatus::Failed: return "FAILED";
  }
  return "?";
}

}  // namespace

std::uint32_t parseAppId(std::string_view s) {
  std::uint32_t id = 0;
  const auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), id);
  if (s.empty() || ec != std::errc() || p != s.data() + s.size() || id == 0)
    throw std::invalid_argument("'" + std::string(s) +
                                "' is not an app id (a number like 1086940; find it with: steam-shelfmark list <name>)");
  return id;
}

const AppEntry& requireApp(const AppInfoFile& f, std::uint32_t id) {
  const AppEntry* e = f.find(id);
  if (!e)
    throw std::runtime_error("app " + std::to_string(id) +
                             " is not in appinfo.vdf; find app ids with: steam-shelfmark list <name>");
  return *e;
}

std::vector<std::uint8_t> readAppinfo(const fs::path& path, bool isDefault) {
  std::error_code ec;
  if (!fs::exists(path, ec)) {
    if (isDefault)
      throw std::runtime_error("Steam's appinfo.vdf not found at " + path.string() +
                               "\nIs Steam installed, and has it been started at least once? "
                               "Use -f <path> to choose another file.");
    throw std::runtime_error("no such file: " + path.string());
  }
  if (fs::is_directory(path, ec)) throw std::runtime_error(path.string() + " is a directory, not appinfo.vdf");
  if (::access(path.c_str(), R_OK) != 0)
    throw std::runtime_error("cannot read " + path.string() + ": " + std::strerror(errno));
  return readFile(path);
}

int cmdSet(const Context& ctx, std::uint32_t appId, Field field, const std::string& value) {
  requireApp(ctx.file, appId);
  Overrides all = Overrides::load(ctx.overridesPath);

  // Apply just this app's override (with the new value) through the same
  // logic as `apply`, so originals are recorded the same way.
  Overrides one;
  AppOverride& ov = one.apps[appId] = all.apps.contains(appId) ? all.apps.at(appId) : AppOverride{};
  (field == Field::Name ? ov.name : ov.sortas) = value;
  AppInfoFile edited = ctx.file;
  const auto report = applyOverrides(edited, one);
  const auto& r = report.apps.front();
  if (r.status == ApplyStatus::Failed) throw std::runtime_error("app " + std::to_string(appId) + ": " + r.error);
  all.apps[appId] = one.apps.at(appId);

  std::cout << "app " << appLabel(ctx.file, appId) << "\n";
  printChanges(ctx.file, edited, appId);
  if (!report.fileChanged) std::cout << "  appinfo.vdf already has this value\n";
  printTableGrowth(ctx.file, edited);

  const bool saveOverrides = !sameAsSaved(ctx.overridesPath, all);
  commit(ctx, report.fileChanged ? &edited : nullptr, {appId}, saveOverrides ? &all : nullptr,
         Order::OverridesFirst);
  return 0;
}

int cmdApply(const Context& ctx) {
  if (!fs::exists(ctx.overridesPath)) {
    std::cout << "no saved edits yet (" << ctx.overridesPath.string() << ")\n";
    return 0;
  }
  Overrides all = Overrides::load(ctx.overridesPath);
  AppInfoFile edited = ctx.file;
  const auto report = applyOverrides(edited, all);

  std::set<std::uint32_t> changed;
  std::size_t counts[4] = {};
  for (const auto& r : report.apps) {
    ++counts[static_cast<int>(r.status)];
    std::cout << std::left << std::setw(10) << r.appId << statusWord(r.status);
    if (const auto name = commonString(edited, r.appId, "name")) std::cout << "  " << *name;
    std::cout << "\n";
    if (r.status == ApplyStatus::Applied) {
      changed.insert(r.appId);
      printChanges(ctx.file, edited, r.appId);
    }
    if (r.status == ApplyStatus::Failed) std::cout << "  " << r.error << "\n";
    if (r.originalUpdated) {
      const AppOverride& ov = all.apps.at(r.appId);
      std::cout << "  recorded original: name " << show(ov.originalName) << ", sortas " << show(ov.originalSortas)
                << "\n";
    }
  }
  printTableGrowth(ctx.file, edited);
  std::cout << counts[0] << " applied, " << counts[1] << " already in effect, " << counts[2]
            << " not in appinfo.vdf, " << counts[3] << " failed\n";

  commit(ctx, report.fileChanged ? &edited : nullptr, changed, report.overridesChanged ? &all : nullptr,
         Order::OverridesFirst);
  return counts[3] ? 1 : 0;
}

int cmdListOverrides(const Context& ctx) {
  if (!fs::exists(ctx.overridesPath)) {
    std::cout << "no saved edits yet (" << ctx.overridesPath.string() << ")\n";
    return 0;
  }
  const Overrides all = Overrides::load(ctx.overridesPath);
  if (all.apps.empty()) {
    std::cout << "no saved edits (" << ctx.overridesPath.string() << ")\n";
    return 0;
  }

  // Dry-run apply on copies: whatever it would change is what Steam replaced.
  AppInfoFile probeFile = ctx.file;
  Overrides probe = all;
  const auto report = applyOverrides(probeFile, probe);

  for (const auto& r : report.apps) {
    const AppOverride& ov = all.apps.at(r.appId);
    const char* status = r.status == ApplyStatus::AlreadyApplied ? "active"
                         : r.status == ApplyStatus::Applied      ? "overwritten by Steam (run apply)"
                         : r.status == ApplyStatus::MissingApp   ? "not in appinfo.vdf"
                                                                 : "error";
    std::cout << appLabel(ctx.file, r.appId) << ": " << status << "\n";
    if (r.status == ApplyStatus::Failed) std::cout << "  " << r.error << "\n";
    auto field = [&](const char* key, const std::optional<std::string>& ours, const Original& original) {
      if (!ours) return;
      std::cout << "  " << std::left << std::setw(8) << (std::string(key) + ":") << show(ours)
                << "  (original: " << show(original) << ")";
      const auto now = commonString(ctx.file, r.appId, key);
      if (r.status != ApplyStatus::MissingApp && now != ours) std::cout << "  now: " << show(now);
      std::cout << "\n";
    };
    field("name", ov.name, ov.originalName);
    field("sortas", ov.sortas, ov.originalSortas);
  }

  if (isSteamsOwnFile(ctx.appinfoPath) && isSteamRunning())
    std::cerr << "note: Steam is running; appinfo.vdf on disk shows the state from Steam's last quit\n";
  return 0;
}

int cmdRemove(const Context& ctx, std::uint32_t appId, RevertFields fields) {
  Overrides all = Overrides::load(ctx.overridesPath);
  if (!all.apps.contains(appId))
    throw std::runtime_error("no saved edit for app " + std::to_string(appId) + " (see list-overrides)");
  AppOverride ov = all.apps.at(appId);
  if (fields.name && fields.sortas == false && !ov.name)
    throw std::runtime_error("app " + std::to_string(appId) + " has no saved name edit");
  if (fields.sortas && fields.name == false && !ov.sortas)
    throw std::runtime_error("app " + std::to_string(appId) + " has no saved sortas edit");

  AppInfoFile edited = ctx.file;
  const bool changed = revertOverride(edited, appId, ov, fields);

  std::cout << "app " << appLabel(ctx.file, appId) << "\n";
  if (!ctx.file.find(appId)) std::cout << "  not in appinfo.vdf; only forgetting the saved edit\n";
  auto field = [&](const char* key, bool selected, std::optional<std::string>& ours, Original& original) {
    if (!selected || !ours) return;
    const auto before = commonString(ctx.file, appId, key), after = commonString(edited, appId, key);
    std::cout << "  " << std::left << std::setw(8) << (std::string(key) + ":");
    if (before != after)
      std::cout << show(before) << " -> " << show(after) << " (original restored)\n";
    else if (!ctx.file.find(appId))
      std::cout << "forgetting " << show(ours) << "\n";
    else if (before != ours)
      std::cout << "left as " << show(before) << " (Steam already replaced our value)\n";
    else
      std::cout << "left as " << show(before) << " (original unknown)\n";
    ours.reset();
    original = {};
  };
  field("name", fields.name, ov.name, ov.originalName);
  field("sortas", fields.sortas, ov.sortas, ov.originalSortas);

  if (ov.empty())
    all.apps.erase(appId);
  else
    all.apps[appId] = ov;
  commit(ctx, changed ? &edited : nullptr, {appId}, &all, Order::AppinfoFirst);
  return 0;
}

int cmdBackups(const fs::path& appinfoPath) {
  const BackupPolicy policy = backupPolicy(appinfoPath);
  const auto backups = listBackups(policy.dir, appinfoPath.filename().string());
  if (backups.empty()) {
    std::cout << "no backups of " << appinfoPath.string() << " yet (they go to " << policy.dir.string() << ")\n";
  } else {
    std::cout << "backups of " << appinfoPath.string() << ", newest first (the newest " << policy.keep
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
  if (isSteamsOwnFile(appinfoPath)) {
    const auto old = listBackups(appinfoPath.parent_path(), appinfoPath.filename().string());
    if (!old.empty())
      std::cout << "\n" << old.size() << " older backup(s) next to appinfo.vdf, from earlier versions; delete with:\n"
                << "  rm \"" << appinfoPath.parent_path().string() << "\"/" << appinfoPath.filename().string()
                << ".bak-*\n";
  }
  return 0;
}

}  // namespace cli
