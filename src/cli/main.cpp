// SPDX-License-Identifier: GPL-3.0-or-later
// steam-shelfmark — rename games in Steam's appinfo.vdf and keep them renamed.
// Commands that write live in edit.cpp and go through safeReplace/atomicWrite.
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

#include "appinfo/appinfo.hpp"
#include "edit.hpp"
#include "shelfmark/io.hpp"

namespace fs = std::filesystem;
using namespace appinfo;

namespace {

void usage() {
  std::cerr <<
      R"(usage: steam-shelfmark <command> [args] [options]

Renaming (refused while Steam is running; appinfo.vdf is backed up before each write):
  set-name <appid> <name>      save and apply a new display name
  set-sortas <appid> <text>    save and apply the text the library sorts by
  apply                        re-apply every saved edit (after Steam overwrote them)
  list-overrides               saved edits and whether appinfo.vdf has them now
  remove <appid> [--name|--sortas]
                               restore the original and forget the saved edit
                               (both fields unless one is given)

Inspecting:
  info                 format version, app count, string table size
  list [filter]        app IDs and names (case-insensitive filter)
  name <appid>         print one app's name
  dump <appid>         print one app's metadata as text VDF
  header <appid>       an entry's header fields and stored vs recomputed hashes
  verify               recompute each entry's text and binary hash, compare to stored
  hashtext <appid>     the exact text whose SHA-1 is the entry's text hash
  roundtrip [--out F]  parse + re-encode, confirm output is byte-identical

Options:
  --dry-run            show what would change, write nothing
  -f, --file <path>    appinfo.vdf to use (default below)
  --overrides <path>   saved edits file (default below)

appinfo.vdf: )" << defaultAppInfoPath().string() << R"(
saved edits: )";
  try {
    std::cerr << shelfmark::defaultOverridesPath().string() << "\n";
  } catch (const std::exception&) {
    std::cerr << "(HOME not set; use --overrides)\n";
  }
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
  std::optional<fs::path> overridesPath;
  std::optional<fs::path> outPath;
  bool dryRun = false;
  shelfmark::RevertFields fields{.name = false, .sortas = false};
  std::vector<std::string> pos;
  for (std::size_t i = 0; i < args.size(); ++i) {
    const std::string& a = args[i];
    const bool hasValue = i + 1 < args.size();
    if ((a == "-f" || a == "--file") && hasValue)
      path = args[++i];
    else if (a == "--overrides" && hasValue)
      overridesPath = args[++i];
    else if (a == "--out" && hasValue)
      outPath = args[++i];
    else if (a == "--dry-run")
      dryRun = true;
    else if (a == "--name")
      fields.name = true;
    else if (a == "--sortas")
      fields.sortas = true;
    else if (a.starts_with("-") && a.size() > 1 && pos.size() < 2) {
      std::cerr << "error: unknown option " << a << "\n";
      return 2;
    } else
      pos.push_back(a);
  }
  if (!fields.name && !fields.sortas) fields = {.name = true, .sortas = true};

  try {
    const std::string cmd = pos.at(0);
    const auto bytes = readFile(path);
    const auto file = AppInfoFile::parse(bytes);
    const cli::Context ctx{.appinfoPath = path,
                           .overridesPath = overridesPath ? *overridesPath : shelfmark::defaultOverridesPath(),
                           .file = file,
                           .dryRun = dryRun};

    if (cmd == "info") return cmdInfo(file, path);
    if (cmd == "list") return cmdList(file, pos.size() > 1 ? std::optional(pos[1]) : std::nullopt);
    if (cmd == "verify") return cmdVerify(file);
    if (cmd == "roundtrip") return cmdRoundtrip(bytes, file, outPath);
    if (cmd == "set-name" && pos.size() == 3)
      return cli::cmdSet(ctx, parseAppId(pos[1]), cli::Field::Name, pos[2]);
    if (cmd == "set-sortas" && pos.size() == 3)
      return cli::cmdSet(ctx, parseAppId(pos[1]), cli::Field::SortAs, pos[2]);
    if (cmd == "apply" && pos.size() == 1) return cli::cmdApply(ctx);
    if (cmd == "list-overrides" && pos.size() == 1) return cli::cmdListOverrides(ctx);
    if (cmd == "remove" && pos.size() == 2) return cli::cmdRemove(ctx, parseAppId(pos[1]), fields);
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
