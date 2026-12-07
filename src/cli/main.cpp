// retitle — inspect Steam's appinfo.vdf. Read-only for now: nothing here writes
// to Steam's own file. `roundtrip --out` writes only to a path you give it.
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

#include "appinfo/appinfo.hpp"

namespace fs = std::filesystem;
using namespace appinfo;

namespace {

void usage() {
  std::cerr <<
      R"(usage: retitle <command> [args] [-f path/to/appinfo.vdf]

commands:
  info                 format version, app count, string table size
  list [filter]        app IDs and names (case-insensitive filter)
  name <appid>         print one app's name
  dump <appid>         print one app's metadata as text VDF
  verify               check stored binary hashes against SHA-1 of each blob
  roundtrip [--out F]  parse + re-encode, confirm output is byte-identical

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

int cmdVerify(const AppInfoFile& f) {
  if (!f.hasBinaryHash()) {
    std::cout << "v" << f.version << " files have no binary hash; nothing to verify.\n";
    return 0;
  }
  std::size_t ok = 0;
  std::vector<std::uint32_t> bad;
  for (const auto& e : f.apps) {
    if (sha1(e.rawBlob) == e.binaryHash)
      ++ok;
    else
      bad.push_back(e.appId);
  }
  std::cout << ok << "/" << f.apps.size() << " entries match SHA-1(blob as stored)\n";
  if (!bad.empty()) {
    std::cout << "mismatches (first 10):";
    for (std::size_t i = 0; i < bad.size() && i < 10; ++i) std::cout << " " << bad[i];
    std::cout << "\n";
  }
  return bad.empty() ? 0 : 1;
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
  std::vector<std::string> pos;
  for (std::size_t i = 0; i < args.size(); ++i) {
    if ((args[i] == "-f" || args[i] == "--file") && i + 1 < args.size())
      path = args[++i];
    else if (args[i] == "--out" && i + 1 < args.size())
      outPath = args[++i];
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
