// SPDX-License-Identifier: GPL-3.0-or-later
// steam-shelfmark — rename games in Steam's appinfo.vdf and keep them renamed.
// The command table below drives parsing, argument checks and help.
// Commands that write live in edit.cpp and go through safeReplace/atomicWrite.
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "appinfo/appinfo.hpp"
#include "edit.hpp"
#include "shelfmark/io.hpp"

#ifndef SHELFMARK_VERSION
#define SHELFMARK_VERSION "dev"
#endif

namespace fs = std::filesystem;
using namespace appinfo;

namespace {

constexpr int kExitOk = 0, kExitError = 1, kExitUsage = 2;

// Wrong command line: exit 2. `command` (if known) points the hint at its help.
struct UsageError : std::runtime_error {
  explicit UsageError(const std::string& what, std::string command = {})
      : std::runtime_error(what), command(std::move(command)) {}
  std::string command;
};

std::string lower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
  return s;
}

using cli::requireApp;

int cmdInfo(const AppInfoFile& f, const fs::path& path) {
  std::cout << "file:         " << path.string() << "\n"
            << "version:      v" << f.version << "\n"
            << "universe:     " << f.universe << "\n"
            << "apps:         " << f.apps.size() << "\n";
  if (f.hasStringTable()) std::cout << "string table: " << f.stringTable.size() << " keys\n";
  return 0;
}

int cmdList(const AppInfoFile& f, const std::optional<std::string>& filter, bool gamesOnly) {
  const std::string needle = filter ? lower(*filter) : "";
  for (const auto& e : f.apps) {
    const std::string* n = e.name();
    const std::string name = n ? *n : "<no name>";
    if (!needle.empty() && lower(name).find(needle) == std::string::npos) continue;
    if (gamesOnly) {
      const KvNode* type = e.data.findPath({"appinfo", "common", "type"});
      if (!type || type->type != KvType::String || !shelfmark::isGameType(type->value)) continue;
    }
    std::cout << e.appId << "\t" << name << "\n";
  }
  return 0;
}

void reportMatches(const char* label, std::size_t total, const std::vector<std::uint32_t>& bad) {
  std::cout << label << ": " << (total - bad.size()) << "/" << total << " match";
  if (!bad.empty()) {
    std::cout << "; mismatches (first 10):";
    for (std::size_t i = 0; i < bad.size() && i < 10; ++i) std::cout << " " << bad[i];
  }
  std::cout << "\n";
}

std::span<const std::uint8_t> asBytes(const std::string& s) {
  return {reinterpret_cast<const std::uint8_t*>(s.data()), s.size()};
}

int cmdVerify(const AppInfoFile& f) {
  std::vector<std::uint32_t> badText, badBinary;
  for (const auto& e : f.apps) {
    try {
      if (sha1(asBytes(textVdfForHash(e.data))) != e.textHash) badText.push_back(e.appId);
    } catch (const std::runtime_error&) {  // a value type with no known text form
      badText.push_back(e.appId);
    }
    if (f.hasBinaryHash() && sha1(e.rawBlob) != e.binaryHash) badBinary.push_back(e.appId);
  }
  if (f.hasBinaryHash()) reportMatches("binary hash (SHA-1 of blob as stored) ", f.apps.size(), badBinary);
  // Informational: on real files only part of the stored text hashes are
  // reproducible from the binary data (see CLAUDE.md), so this doesn't fail verify.
  reportMatches("text hash   (SHA-1 of hashtext output)", f.apps.size(), badText);
  return badBinary.empty() ? 0 : 1;
}

int cmdHeader(const AppInfoFile& f, const AppEntry& e) {
  const std::string text = textVdfForHash(e.data);
  const auto textNow = sha1(asBytes(text));
  std::cout << "app:           " << e.appId << "\n"
            << "name:          " << (e.name() ? *e.name() : "<no name>") << "\n"
            << "infoState:     " << e.infoState << "\n"
            << "lastUpdated:   " << e.lastUpdated << "\n"
            << "changeNumber:  " << e.changeNumber << "\n"
            << "picsToken:     " << (e.picsToken ? "set" : "0") << "\n"  // a secret: don't print it
            << "text hash:     " << toHex(e.textHash)
            << (textNow == e.textHash ? "  (= recomputed)" : "  (recomputed: " + toHex(textNow) + ")") << "\n";
  if (f.hasBinaryHash())
    std::cout << "binary hash:   " << toHex(e.binaryHash)
              << (sha1(e.rawBlob) == e.binaryHash ? "  (= SHA-1 of blob)" : "  (MISMATCH)") << "\n";
  return 0;
}

int cmdRoundtrip(const std::vector<std::uint8_t>& original, const AppInfoFile& f, const std::optional<fs::path>& out) {
  const auto encoded = f.serialize();
  if (out) {
    if (fs::exists(*out) && fs::equivalent(*out, defaultAppInfoPath()))
      throw std::runtime_error("refusing to overwrite Steam's own appinfo.vdf");
    writeFile(*out, encoded);
    std::cout << "wrote " << encoded.size() << " bytes to " << out->string() << "\n";
  }
  if (encoded == original) {
    std::cout << "round-trip OK: " << encoded.size() << " bytes, identical\n";
    return 0;
  }
  const auto mm = std::mismatch(original.begin(), original.end(), encoded.begin(), encoded.end());
  std::cout << "round-trip MISMATCH: original " << original.size() << " bytes, re-encoded " << encoded.size()
            << " bytes, first difference at offset " << std::distance(original.begin(), mm.first) << "\n";
  return 1;
}

// ---------------------------------------------------------------------------
// Command table

struct Args {
  std::vector<std::string> pos;  // positional arguments after the command name
  bool dryRun = false, saveOnly = false, name = false, sortas = false, games = false, whenSteamQuits = false;
  std::optional<fs::path> out;
  fs::path appinfoPath = defaultAppInfoPath();
  bool appinfoGiven = false;  // -f was used
  std::optional<fs::path> overridesPath;
};

struct Invocation {
  std::string_view command;
  const Args& args;
  const std::vector<std::uint8_t>& bytes;
  const AppInfoFile& file;
  cli::Context& ctx;  // the session changes as commands write
};

enum class Section { Rename, Inspect, Diagnostics };
enum Option : unsigned { kDryRun = 1, kFields = 2, kOut = 4, kSaveOnly = 8, kGames = 16, kWhenQuits = 32 };

struct Command {
  std::string_view name;
  std::string_view args;  // synopsis of the positional arguments
  std::size_t minArgs, maxArgs;
  unsigned options;
  Section section;
  std::string_view summary;
  std::string_view details;
  int (*run)(const Invocation&);
  int (*runWithoutFile)(const Args&) = nullptr;  // set instead of `run` for commands that don't read appinfo.vdf
};

// A bad app id is wrong usage (exit 2), not a runtime error.
std::uint32_t appIdArg(const Invocation& in) {
  try {
    return cli::parseAppId(in.args.pos.at(0));
  } catch (const std::invalid_argument& e) {
    throw UsageError(e.what(), std::string(in.command));
  }
}

const Command kCommands[] = {
    {"set-name", "<appid> <name>", 2, 2, kDryRun | kSaveOnly, Section::Rename, "save and apply a new display name",
     "Saves the name to the saved-edits file, then writes it into appinfo.vdf.\n"
     "The first time, the name Steam had is recorded so `remove` can restore it.\n"
     "A name starting with '-' needs `--` before it: set-name 70 -- \"-Half-Life-\"\n"
     "While Steam is running, --save-only saves the edit as pending; `apply`\n"
     "puts it into appinfo.vdf once Steam has quit.",
     [](const Invocation& in) { return cli::cmdSet(in.ctx, appIdArg(in), shelfmark::Field::Name, in.args.pos[1]); }},
    {"set-sortas", "<appid> <text>", 2, 2, kDryRun | kSaveOnly, Section::Rename,
     "save and apply the text the library sorts by",
     "Like set-name, for the sort key: the library sorts the app by <text> but\n"
     "still shows its name. \"ZZZ ...\" moves it to the end of the list.\n"
     "--save-only works as for set-name.",
     [](const Invocation& in) { return cli::cmdSet(in.ctx, appIdArg(in), shelfmark::Field::SortAs, in.args.pos[1]); }},
    {"apply", "", 0, 0, kDryRun | kWhenQuits, Section::Rename, "re-apply every saved edit (after Steam overwrote them)",
     "Writes every saved edit into appinfo.vdf in one go. Steam replaces an app's\n"
     "data when Valve updates it; run this after that happens. Apps already\n"
     "edited are left alone. Exits 1 if any app could not be edited.\n"
     "--when-steam-quits waits until Steam has quit (and finished writing\n"
     "appinfo.vdf), then applies: start it, then quit Steam.",
     [](const Invocation& in) { return cli::cmdApply(in.ctx); }},
    {"list-overrides", "", 0, 0, 0, Section::Rename, "saved edits and whether appinfo.vdf has them now",
     "Shows each saved edit, the original it replaced, and its status:\n"
     "active, overwritten by Steam (run apply), or not in appinfo.vdf.",
     [](const Invocation& in) { return cli::cmdListOverrides(in.ctx); }},
    {"remove", "<appid>", 1, 1, kDryRun | kFields | kSaveOnly, Section::Rename,
     "restore the original and forget the saved edit",
     "Puts the recorded original back into appinfo.vdf (only where the file\n"
     "still has our value) and deletes the saved edit. --name or --sortas\n"
     "limits it to one field; the default is both. With --save-only (Steam\n"
     "running), restoring is queued for the next `apply`.",
     [](const Invocation& in) {
       shelfmark::RevertFields f{.name = in.args.name, .sortas = in.args.sortas};
       if (!f.name && !f.sortas) f = {.name = true, .sortas = true};
       return cli::cmdRemove(in.ctx, appIdArg(in), f);
     }},
    {"backups", "", 0, 0, 0, Section::Rename, "list appinfo.vdf backups and how to restore one",
     "Every write backs up appinfo.vdf first. Backups of Steam's own file go to\n"
     "~/Library/Application Support/steam-shelfmark/backups/; a file given with\n"
     "-f is backed up next to itself. The newest 10 are kept.",
     nullptr, [](const Args& args) { return cli::cmdBackups(args.appinfoPath); }},
    {"list", "[filter]", 0, 1, kGames, Section::Inspect, "app IDs and names (case-insensitive filter)",
     "appinfo.vdf also lists tools, configs, DLC and other apps; --games shows\n"
     "only games and demos.",
     [](const Invocation& in) {
       return cmdList(in.file, in.args.pos.empty() ? std::nullopt : std::optional(in.args.pos[0]), in.args.games);
     }},
    {"name", "<appid>", 1, 1, 0, Section::Inspect, "print one app's name", "",
     [](const Invocation& in) {
       const std::string* n = requireApp(in.file, appIdArg(in)).name();
       std::cout << (n ? *n : "<no name>") << "\n";
       return kExitOk;
     }},
    {"dump", "<appid>", 1, 1, 0, Section::Inspect, "print one app's metadata as text", "",
     [](const Invocation& in) {
       std::cout << kvToText(requireApp(in.file, appIdArg(in)).data);
       return kExitOk;
     }},
    {"info", "", 0, 0, 0, Section::Inspect, "format version, app count, string table size", "",
     [](const Invocation& in) { return cmdInfo(in.file, in.args.appinfoPath); }},
    {"header", "<appid>", 1, 1, 0, Section::Diagnostics, "an entry's header fields and stored vs recomputed hashes", "",
     [](const Invocation& in) { return cmdHeader(in.file, requireApp(in.file, appIdArg(in))); }},
    {"verify", "", 0, 0, 0, Section::Diagnostics, "recompute every entry's hashes and compare them to the stored ones",
     "Fails if a binary hash doesn't match. Text hashes are informational:\n"
     "Steam's own ones often can't be reproduced.",
     [](const Invocation& in) { return cmdVerify(in.file); }},
    {"hashtext", "<appid>", 1, 1, 0, Section::Diagnostics, "the exact text whose SHA-1 is the entry's text hash", "",
     [](const Invocation& in) {
       std::cout << textVdfForHash(requireApp(in.file, appIdArg(in)).data);
       return kExitOk;
     }},
    {"roundtrip", "", 0, 0, kOut, Section::Diagnostics,
     "parse and re-encode the file; check it comes out byte-identical",
     "--out <file> also writes the re-encoded file (never Steam's own).",
     [](const Invocation& in) { return cmdRoundtrip(in.bytes, in.file, in.args.out); }},
};

const Command* findCommand(std::string_view name) {
  for (const auto& c : kCommands)
    if (c.name == name) return &c;
  return nullptr;
}

std::string synopsis(const Command& c) {
  std::string s = "steam-shelfmark " + std::string(c.name);
  if (!c.args.empty()) s += " " + std::string(c.args);
  if (c.options & kFields) s += " [--name|--sortas]";
  if (c.options & kOut) s += " [--out <file>]";
  if (c.options & kGames) s += " [--games]";
  if (c.options & kWhenQuits) s += " [--when-steam-quits]";
  if (c.options & kSaveOnly) s += " [--save-only]";
  if (c.options & kDryRun) s += " [--dry-run]";
  return s;
}

std::size_t editDistance(std::string_view a, std::string_view b) {
  std::vector<std::size_t> row(b.size() + 1);
  for (std::size_t j = 0; j <= b.size(); ++j) row[j] = j;
  for (std::size_t i = 1; i <= a.size(); ++i) {
    std::size_t diag = row[0];
    row[0] = i;
    for (std::size_t j = 1; j <= b.size(); ++j) {
      const std::size_t up = row[j];
      row[j] = std::min({row[j] + 1, row[j - 1] + 1, diag + (a[i - 1] != b[j - 1])});
      diag = up;
    }
  }
  return row[b.size()];
}

std::string paths() {
  std::string s = "appinfo.vdf: " + defaultAppInfoPath().string() + "\nsaved edits: ";
  try {
    s += shelfmark::defaultOverridesPath().string();
  } catch (const std::exception&) {
    s += "(HOME not set; use --overrides)";
  }
  return s + "\n";
}

void printHelp(std::ostream& out) {
  out << "steam-shelfmark " SHELFMARK_VERSION " - rename games in your Steam library (macOS)\n\n"
      << "usage: steam-shelfmark <command> [arguments] [options]\n";
  const std::pair<Section, const char*> sections[] = {
      {Section::Rename, "Renaming (quit Steam first; appinfo.vdf is backed up before each write)"},
      {Section::Inspect, "Inspecting"},
      {Section::Diagnostics, "Diagnostics"}};
  auto left = [](const Command& c) { return std::string(c.name) + (c.args.empty() ? "" : " " + std::string(c.args)); };
  std::size_t width = 0;
  for (const auto& c : kCommands) width = std::max(width, left(c).size());
  for (const auto& [section, title] : sections) {
    out << "\n" << title << ":\n";
    for (const auto& c : kCommands)
      if (c.section == section)
        out << "  " << left(c) << std::string(width + 2 - left(c).size(), ' ') << c.summary << "\n";
  }
  out << "\nOptions:\n"
         "  --dry-run                  show what would change, write nothing\n"
         "  --save-only                save the edit as pending; apply it later (Steam running)\n"
         "  --name, --sortas           remove: only this field\n"
         "  --games                    list: only games and demos\n"
         "  --when-steam-quits         apply: wait until Steam has quit, then apply\n"
         "  -f, --file <path>          appinfo.vdf to use\n"
         "  --overrides <path>         saved-edits file to use\n"
         "  -h, --help                 help (also: help <command>)\n"
         "  --version                  print the version\n"
         "\nExit status: 0 ok, 1 error, 2 wrong usage.\n\n"
      << paths();
}

void printCommandHelp(const Command& c) {
  std::string summary(c.summary);
  summary[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(summary[0])));
  std::cout << "usage: " << synopsis(c) << "\n\n" << summary << ".\n";
  if (!c.details.empty()) std::cout << "\n" << c.details << "\n";
  std::cout << "\nCommon options: -f <appinfo.vdf>, --overrides <saved-edits file>\n";
}

// Throws UsageError if `args` doesn't fit command `c`.
void checkArgs(const Command& c, const Args& args) {
  const std::string name(c.name);
  const std::size_t n = args.pos.size();
  if (n < c.minArgs) throw UsageError(name + " needs " + std::string(c.args));
  if (n > c.maxArgs)
    throw UsageError(c.maxArgs == 0 ? name + " takes no arguments"
                                    : name + " takes only " + std::string(c.args) + ", got " + std::to_string(n) +
                                          " arguments (quote names with spaces)");
  auto reject = [&](bool given, unsigned option, const char* flag) {
    if (given && !(c.options & option)) throw UsageError(name + " doesn't take " + flag);
  };
  reject(args.dryRun, kDryRun, "--dry-run");
  reject(args.saveOnly, kSaveOnly, "--save-only");
  if (args.dryRun && args.saveOnly) throw UsageError("give --dry-run or --save-only, not both");
  reject(args.name || args.sortas, kFields, args.name ? "--name" : "--sortas");
  reject(args.out.has_value(), kOut, "--out");
  reject(args.games, kGames, "--games");
  reject(args.whenSteamQuits, kWhenQuits, "--when-steam-quits");
  if (args.whenSteamQuits && args.dryRun) throw UsageError("give --when-steam-quits or --dry-run, not both");
  if (args.name && args.sortas) throw UsageError("give --name or --sortas, not both (no flag means both)");
}

int run(std::span<char*> argv) {
  std::vector<std::string> raw(argv.begin(), argv.end());
  if (raw.empty()) {
    printHelp(std::cerr);
    return kExitUsage;
  }

  Args args;
  std::optional<std::string> command;
  bool help = false, version = false, endOfOptions = false;
  for (std::size_t i = 0; i < raw.size(); ++i) {
    const std::string& a = raw[i];
    auto value = [&](const char* what) -> std::string {
      if (i + 1 >= raw.size()) throw UsageError(a + " needs " + what);
      return raw[++i];
    };
    if (endOfOptions || a == "-" || !a.starts_with("-")) {
      if (!command)
        command = a;
      else
        args.pos.push_back(a);
    } else if (a == "--")
      endOfOptions = true;
    else if (a == "-f" || a == "--file")
      args.appinfoPath = value("a path to appinfo.vdf"), args.appinfoGiven = true;
    else if (a == "--overrides")
      args.overridesPath = value("a path to the saved-edits file");
    else if (a == "--out")
      args.out = value("a path");
    else if (a == "--dry-run")
      args.dryRun = true;
    else if (a == "--save-only")
      args.saveOnly = true;
    else if (a == "--games")
      args.games = true;
    else if (a == "--when-steam-quits")
      args.whenSteamQuits = true;
    else if (a == "--name")
      args.name = true;
    else if (a == "--sortas")
      args.sortas = true;
    else if (a == "-h" || a == "--help")
      help = true;
    else if (a == "--version")
      version = true;
    else
      throw UsageError("unknown option " + a);
  }

  if (version || command == "version") {
    std::cout << "steam-shelfmark " SHELFMARK_VERSION "\n";
    return kExitOk;
  }
  if (command == "help") {
    if (args.pos.empty()) {
      printHelp(std::cout);
      return kExitOk;
    }
    command = args.pos[0];
    help = true;
  }
  if (!command) {
    if (help) {
      printHelp(std::cout);
      return kExitOk;
    }
    throw UsageError("no command given");
  }

  const Command* c = findCommand(*command);
  if (!c) {
    std::string msg = "unknown command '" + *command + "'";
    const Command* best = nullptr;
    std::size_t bestDist = 3;  // suggest only close matches
    for (const auto& cand : kCommands)
      if (const auto d = editDistance(*command, cand.name); d < bestDist) best = &cand, bestDist = d;
    if (best) msg += "; did you mean '" + std::string(best->name) + "'?";
    throw UsageError(msg);
  }
  if (help) {
    printCommandHelp(*c);
    return kExitOk;
  }
  try {
    checkArgs(*c, args);
  } catch (const UsageError& e) {
    throw UsageError(std::string(e.what()) + "\nusage: " + synopsis(*c), std::string(c->name));
  }

  if (c->runWithoutFile) return c->runWithoutFile(args);
  shelfmark::Paths paths = shelfmark::Paths::defaults();
  paths.appinfo = args.appinfoPath;
  if (args.overridesPath) paths.overrides = *args.overridesPath;
  shelfmark::Session session = shelfmark::Session::open(paths);
  if (!session.status().ok()) cli::fail(session.status(), args.appinfoGiven);
  cli::Context ctx{
      .session = session, .dryRun = args.dryRun, .saveOnly = args.saveOnly, .whenSteamQuits = args.whenSteamQuits};
  return c->run({.command = c->name, .args = args, .bytes = session.bytes(), .file = session.file(), .ctx = ctx});
}

}  // namespace

int main(int argc, char** argv) {
  try {
    return run({argv + 1, static_cast<std::size_t>(argc - 1)});
  } catch (const UsageError& e) {
    std::cerr << "error: " << e.what() << "\n"
              << (e.command.empty() ? "see: steam-shelfmark --help" : "see: steam-shelfmark help " + e.command) << "\n";
    return kExitUsage;
  } catch (const std::exception& e) {
    std::cerr << "error: " << e.what() << "\n";
    return kExitError;
  }
}
