// steam-shelfmark — inspect Steam's appinfo.vdf and rename apps in it.
// Only set-name and set-sortas write, always through applyEdit/shelfmark::safeReplace.
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <functional>
#include <iomanip>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

#include "appinfo/appinfo.hpp"
#include "shelfmark/io.hpp"

namespace fs = std::filesystem;
using namespace appinfo;

namespace {

void usage() {
  std::cerr <<
      R"(usage: steam-shelfmark <command> [args] [-f path/to/appinfo.vdf]

commands:
  info                 format version, app count, string table size
  list [filter]        app IDs and names (case-insensitive filter)
  name <appid>         print one app's name
  dump <appid>         print one app's metadata as text VDF
  verify               recompute each entry's text and binary hash, compare to stored
  hashtext <appid>     print the exact text whose SHA-1 is the entry's text hash
  header <appid>       print an entry's header fields and stored vs recomputed hashes
  roundtrip [--out F]  parse + re-encode, confirm output is byte-identical
  set-name <appid> <name> [--dry-run]
                       rename an app; recomputes both hashes, backs up the file,
                       refuses while Steam is running
  set-sortas <appid> <sort name> [--dry-run]
  set-sortas <appid> --remove [--dry-run]
                       set or remove the name the library sorts by (same safety)

default file: )" << defaultAppInfoPath().string()
            << "\n";
}

std::string lower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
  return s;
}

std::uint32_t parseAppId(const std::string& s) {
  try {
    const unsigned long v = std::stoul(s);
    if (v == 0 || v > 0xFFFFFFFFul) throw std::out_of_range("app id");
    return static_cast<std::uint32_t>(v);
  } catch (const std::exception&) {
    throw std::runtime_error("not a valid app id: " + s);
  }
}

const AppEntry& requireApp(const AppInfoFile& f, std::uint32_t id) {
  const AppEntry* e = f.find(id);
  if (!e) throw std::runtime_error("app " + std::to_string(id) + " not in appinfo.vdf");
  return *e;
}

int cmdInfo(const AppInfoFile& f, const fs::path& path) {
  std::cout << "file:         " << path.string() << "\n"
            << "version:      v" << f.version << "\n"
            << "universe:     " << f.universe << "\n"
            << "apps:         " << f.apps.size() << "\n";
  if (f.hasStringTable()) std::cout << "string table: " << f.stringTable.size() << " keys\n";
  return 0;
}

int cmdList(const AppInfoFile& f, const std::optional<std::string>& filter) {
  const std::string needle = filter ? lower(*filter) : "";
  for (const auto& e : f.apps) {
    const std::string* n = e.name();
    const std::string name = n ? *n : "<no name>";
    if (!needle.empty() && lower(name).find(needle) == std::string::npos) continue;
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
    if (sha1(asBytes(textVdfForHash(e.data))) != e.textHash) badText.push_back(e.appId);
    if (f.hasBinaryHash() && sha1(e.rawBlob) != e.binaryHash) badBinary.push_back(e.appId);
  }
  if (f.hasBinaryHash())
    reportMatches("binary hash (SHA-1 of blob as stored) ", f.apps.size(), badBinary);
  // Informational: on real files only part of the stored text hashes are
  // reproducible from the binary data (see CLAUDE.md), so this doesn't fail verify.
  reportMatches("text hash   (SHA-1 of hashtext output)", f.apps.size(), badText);
  return badBinary.empty() ? 0 : 1;
}

bool isSteamsOwnFile(const fs::path& p) {
  const fs::path steam = defaultAppInfoPath();
  return fs::exists(steam) && fs::exists(p) && fs::equivalent(p, steam);
}

void requireSteamStopped(const fs::path& target) {
  if (isSteamsOwnFile(target) && shelfmark::isSteamRunning())
    throw std::runtime_error(
        "Steam is running. Quit Steam completely (Steam > Quit Steam) and try again: "
        "Steam rewrites appinfo.vdf when it quits, so edits made now would be lost.");
}

std::string quoted(const std::string* s) { return s ? "\"" + *s + "\"" : "<none>"; }

const std::string* commonString(const AppEntry& e, std::string_view key) {
  const KvNode* n = e.data.findPath({"appinfo", "common", key});
  return (n && n->type == KvType::String) ? &n->value : nullptr;
}

// Shared path for every write: apply `edit` to a copy, check it, show the
// change, and (unless dry run) write it through safeReplace.
int applyEdit(const fs::path& path, std::size_t originalSize, const AppInfoFile& original,
              std::uint32_t appId, std::string_view field, bool dryRun,
              const std::function<void(AppInfoFile&)>& edit) {
  const AppEntry& before = requireApp(original, appId);
  AppInfoFile edited = original;
  edit(edited);
  const AppEntry& after = *edited.find(appId);

  const auto oldValue = commonString(before, field);
  const auto newValue = commonString(after, field);
  if (before.rawBlob == after.rawBlob) {
    std::cout << appId << ": " << field << " is already " << quoted(oldValue) << "; nothing to do\n";
    return 0;
  }

  const auto bytes = edited.serialize();
  checkEncoding(edited, bytes);
  checkOnlyAppChanged(original, edited, appId);

  std::cout << "app:          " << appId << " (" << quoted(before.name()) << ")\n"
            << std::left << std::setw(14) << (std::string(field) + ":") << quoted(oldValue) << " -> "
            << quoted(newValue) << "\n"
            << "text hash:    " << toHex(before.textHash) << " -> " << toHex(after.textHash) << "\n";
  if (edited.hasBinaryHash())
    std::cout << "binary hash:  " << toHex(before.binaryHash) << " -> " << toHex(after.binaryHash) << "\n";
  if (edited.stringTable.size() != original.stringTable.size()) {
    std::cout << "string table: " << original.stringTable.size() << " -> " << edited.stringTable.size()
              << " keys (appended:";
    for (std::size_t i = original.stringTable.size(); i < edited.stringTable.size(); ++i)
      std::cout << " \"" << edited.stringTable[i] << "\"";
    std::cout << ")\n";
  }
  std::cout << "file size:    " << originalSize << " -> " << bytes.size() << " bytes\n";

  if (dryRun) {
    std::cout << "dry run: nothing written\n";
    return 0;
  }

  requireSteamStopped(path);
  const fs::path backup = shelfmark::safeReplace(
      path, bytes,
      {.validate = [&](std::span<const std::uint8_t> written) { checkEncoding(edited, written); },
       .beforeCommit = [&] { requireSteamStopped(path); }});
  std::cout << "backup:       " << backup.string() << "\n"
            << "wrote " << path.string() << "\n";
  return 0;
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
            << "text hash:     " << toHex(e.textHash) << (textNow == e.textHash ? "  (= recomputed)" : "  (recomputed: " + toHex(textNow) + ")") << "\n";
  if (f.hasBinaryHash())
    std::cout << "binary hash:   " << toHex(e.binaryHash)
              << (sha1(e.rawBlob) == e.binaryHash ? "  (= SHA-1 of blob)" : "  (MISMATCH)") << "\n";
  return 0;
}

int cmdRoundtrip(const std::vector<std::uint8_t>& original, const AppInfoFile& f,
                 const std::optional<fs::path>& out) {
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
  std::cout << "round-trip MISMATCH: original " << original.size() << " bytes, re-encoded "
            << encoded.size() << " bytes, first difference at offset "
            << std::distance(original.begin(), mm.first) << "\n";
  return 1;
}

}  // namespace

int main(int argc, char** argv) {
  std::vector<std::string> args(argv + 1, argv + argc);
  if (args.empty() || args[0] == "-h" || args[0] == "--help") {
    usage();
    return args.empty() ? 2 : 0;
  }

  fs::path path = defaultAppInfoPath();
  std::optional<fs::path> outPath;
  bool dryRun = false;
  bool remove = false;
  std::vector<std::string> pos;
  for (std::size_t i = 0; i < args.size(); ++i) {
    if ((args[i] == "-f" || args[i] == "--file") && i + 1 < args.size())
      path = args[++i];
    else if (args[i] == "--out" && i + 1 < args.size())
      outPath = args[++i];
    else if (args[i] == "--dry-run")
      dryRun = true;
    else if (args[i] == "--remove")
      remove = true;
    else
      pos.push_back(args[i]);
  }

  try {
    const std::string cmd = pos.at(0);
    const auto bytes = readFile(path);
    const auto file = AppInfoFile::parse(bytes);

    if (cmd == "info") return cmdInfo(file, path);
    if (cmd == "list") return cmdList(file, pos.size() > 1 ? std::optional(pos[1]) : std::nullopt);
    if (cmd == "verify") return cmdVerify(file);
    if (cmd == "roundtrip") return cmdRoundtrip(bytes, file, outPath);
    if (cmd == "set-name" && pos.size() == 3 && !remove) {
      const auto id = parseAppId(pos[1]);
      return applyEdit(path, bytes.size(), file, id, "name", dryRun,
                       [&](AppInfoFile& f) { f.setName(id, pos[2]); });
    }
    if (cmd == "set-sortas" && (remove ? pos.size() == 2 : pos.size() == 3)) {
      const auto id = parseAppId(pos[1]);
      return applyEdit(path, bytes.size(), file, id, "sortas", dryRun, [&](AppInfoFile& f) {
        if (remove)
          f.removeSortAs(id);
        else
          f.setSortAs(id, pos[2]);
      });
    }
    if (cmd == "header" && pos.size() > 1) return cmdHeader(file, requireApp(file, parseAppId(pos[1])));
    if (cmd == "hashtext" && pos.size() > 1) {
      std::cout << textVdfForHash(requireApp(file, parseAppId(pos[1])).data);
      return 0;
    }
    if ((cmd == "name" || cmd == "dump") && pos.size() > 1) {
      const auto& e = requireApp(file, parseAppId(pos[1]));
      if (cmd == "name") {
        const std::string* n = e.name();
        std::cout << (n ? *n : "<no name>") << "\n";
      } else {
        std::cout << kvToText(e.data);
      }
      return 0;
    }
    usage();
    return 2;
  } catch (const std::exception& ex) {
    std::cerr << "error: " << ex.what() << "\n";
    return 1;
  }
}
