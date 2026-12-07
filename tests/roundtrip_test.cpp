// Builds tiny synthetic appinfo.vdf files (v27, v28, v29) by hand, then checks
// that the parser reads them correctly and the writer reproduces them exactly.
#include <unistd.h>

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <tuple>

#include "appinfo/appinfo.hpp"
#include "bytes.hpp"
#include "shelfmark/io.hpp"

using namespace appinfo;
using detail::ByteWriter;

static int failures = 0;
#define CHECK(cond)                                                          \
  do {                                                                       \
    if (!(cond)) {                                                           \
      std::cerr << __FILE__ << ":" << __LINE__ << ": CHECK failed: " #cond "\n"; \
      ++failures;                                                            \
    }                                                                        \
  } while (0)

namespace {

// appinfo { common { name "<name>"  gameid <int32>  rating <float> [sortas "<s>"] } }
// In indexed (v29) form "sortas" is string-table index 5.
std::vector<std::uint8_t> makeBlob(bool indexed, const std::string& name,
                                   const std::optional<std::string>& sortas = std::nullopt) {
  ByteWriter w;
  auto key = [&](std::uint32_t idx, const char* text) {
    if (indexed) w.put(idx);
    else w.cstring(text);
  };
  w.put<std::uint8_t>(0x00); key(0, "appinfo");
  w.put<std::uint8_t>(0x00); key(1, "common");
  w.put<std::uint8_t>(0x01); key(2, "name"); w.cstring(name);
  w.put<std::uint8_t>(0x02); key(3, "gameid"); w.put<std::int32_t>(4242);
  w.put<std::uint8_t>(0x03); key(4, "rating"); w.put<float>(4.5f);
  if (sortas) { w.put<std::uint8_t>(0x01); key(5, "sortas"); w.cstring(*sortas); }
  w.put<std::uint8_t>(0x08);  // end common
  w.put<std::uint8_t>(0x08);  // end appinfo
  w.put<std::uint8_t>(0x08);  // end root
  return w.take();
}

const std::vector<std::string> tableKeys = {"appinfo", "common", "name", "gameid", "rating"};

struct Sorts {
  std::optional<std::string> hl, hl2;
};

// Two apps; optional sortas on either. The string table gets "sortas"
// appended (index 5) if any app has one, as Steam's would.
std::vector<std::uint8_t> makeFile(int version, const std::string& hl2Name = "Half-Life 2",
                                   const Sorts& sorts = {}) {
  const bool indexed = version >= 29;
  auto keys = tableKeys;
  if (sorts.hl || sorts.hl2) keys.push_back("sortas");
  ByteWriter w;
  w.put(version == 27 ? kMagicV27 : version == 28 ? kMagicV28 : kMagicV29);
  w.put<std::uint32_t>(1);  // universe
  std::size_t offPos = 0;
  if (indexed) {
    offPos = w.size();
    w.put<std::int64_t>(0);
  }

  const std::tuple<std::uint32_t, std::string, std::optional<std::string>> apps[] = {
      {70, "Half-Life", sorts.hl}, {220, hl2Name, sorts.hl2}};
  for (const auto& [id, name, sortas] : apps) {
    const auto blob = makeBlob(indexed, name, sortas);
    const std::uint32_t header = 4 + 4 + 8 + 20 + 4 + (version >= 28 ? 20 : 0);
    w.put(id);
    w.put(static_cast<std::uint32_t>(header + blob.size()));
    w.put<std::uint32_t>(2);           // infoState
    w.put<std::uint32_t>(1700000000);  // lastUpdated
    w.put<std::uint64_t>(0);           // picsToken
    const auto text = textVdfForHash(parseKv(blob, indexed ? &keys : nullptr));
    w.bytes(sha1({reinterpret_cast<const std::uint8_t*>(text.data()), text.size()}));
    w.put<std::uint32_t>(123456);      // changeNumber
    if (version >= 28) w.bytes(sha1(blob));
    w.bytes(blob);
  }
  w.put<std::uint32_t>(0);

  if (indexed) {
    w.patch(offPos, static_cast<std::int64_t>(w.size()));
    w.put(static_cast<std::uint32_t>(keys.size()));
    for (const auto& k : keys) w.cstring(k);
  }
  return w.take();
}

void testSha1() {
  const std::string abc = "abc";
  const auto d = sha1({reinterpret_cast<const std::uint8_t*>(abc.data()), abc.size()});
  CHECK(toHex(d) == "a9993e364706816aba3e25717850c26c9cd0d89d");
  CHECK(toHex(sha1({})) == "da39a3ee5e6b4b0d3255bfef95601890afd80709");
}

void testVersion(int version) {
  const auto bytes = makeFile(version);
  const auto f = AppInfoFile::parse(bytes);

  CHECK(f.version == version);
  CHECK(f.apps.size() == 2);
  const AppEntry* hl2 = f.find(220);
  CHECK(hl2 != nullptr);
  if (hl2) {
    CHECK(hl2->name() && *hl2->name() == "Half-Life 2");
    if (version >= 28) CHECK(sha1(hl2->rawBlob) == hl2->binaryHash);
    const auto text = textVdfForHash(hl2->data);
    CHECK(sha1({reinterpret_cast<const std::uint8_t*>(text.data()), text.size()}) == hl2->textHash);
  }
  CHECK(f.serialize() == bytes);
}

void testTextVdfForHash() {
  // Expected text written out by hand, independent of the serializer. Covers
  // nesting, an empty object, backslash doubling, unescaped quotes and an
  // int32 printed unsigned.
  const auto root = parseKv(makeBlob(false, R"(A\B "C")"), nullptr);
  CHECK(textVdfForHash(root) ==
        "\"appinfo\"\n{\n"
        "\t\"common\"\n\t{\n"
        "\t\t\"name\"\t\t\"A\\\\B \"C\"\"\n"
        "\t\t\"gameid\"\t\t\"4242\"\n"
        "\t\t\"rating\"\t\t\"4.500000\"\n"
        "\t}\n"
        "}\n");

  ByteWriter w;  // { "o" {}  "n" -1 }
  w.put<std::uint8_t>(0x00); w.cstring("o"); w.put<std::uint8_t>(0x08);
  w.put<std::uint8_t>(0x02); w.cstring("n"); w.put<std::int32_t>(-1);
  w.put<std::uint8_t>(0x08);
  CHECK(textVdfForHash(parseKv(w.take(), nullptr)) ==
        "\"o\"\n{\n}\n\"n\"\t\t\"4294967295\"\n");
}

// True if f throws; if `message` is given, the exception's what() must equal it.
template <typename F>
bool throws(F&& f, const char* message = nullptr) {
  try {
    f();
  } catch (const std::exception& e) {
    return !message || std::string(e.what()) == message;
  }
  return false;
}

void testSetName(int version) {
  const auto bytes = makeFile(version);
  const auto original = AppInfoFile::parse(bytes);
  auto f = original;
  f.setName(220, "HL2 (renamed)");

  // The rename must produce exactly what a file built from scratch with that
  // name would contain, both hashes included.
  const auto expected = AppInfoFile::parse(makeFile(version, "HL2 (renamed)"));
  CHECK(f.serialize() == makeFile(version, "HL2 (renamed)"));
  CHECK(f.find(220)->textHash == expected.find(220)->textHash);
  CHECK(f.find(220)->binaryHash == expected.find(220)->binaryHash);
  CHECK(f.find(70)->rawBlob == original.find(70)->rawBlob);

  const auto out = f.serialize();
  CHECK(!throws([&] { checkEncoding(f, out); }));
  CHECK(throws([&] { checkEncoding(original, out); }));  // stale expectation is caught
  auto corrupt = out;
  corrupt[corrupt.size() / 2] ^= 0x01;
  CHECK(throws([&] { checkEncoding(f, corrupt); }));

  CHECK(throws([&] { f.setName(999, "x"); }));  // unknown app
}

void testSortAs(int version) {
  const auto original = AppInfoFile::parse(makeFile(version));
  CHECK(original.find(220)->data.findPath({"appinfo", "common", "sortas"}) == nullptr);

  // First sortas: key appended to the string table (v29), only app 220 changes,
  // and the result equals a file built from scratch with that sortas.
  auto f = original;
  f.setSortAs(220, "Half Life Two");
  CHECK(f.serialize() == makeFile(version, "Half-Life 2", {.hl2 = "Half Life Two"}));
  CHECK(!throws([&] { checkOnlyAppChanged(original, f, 220); }));
  CHECK(throws([&] { checkOnlyAppChanged(original, f, 70); }));
  CHECK(!throws([&] { checkEncoding(f, f.serialize()); }));
  if (version >= 29) {
    CHECK(f.stringTable.size() == tableKeys.size() + 1);
    CHECK(f.stringTable.back() == "sortas");
  } else {
    CHECK(f.stringTable.empty());
  }

  // Second app reuses the key; no second "sortas" in the table.
  const auto withOne = f;
  f.setSortAs(70, "Half Life One");
  CHECK(f.stringTable.size() == withOne.stringTable.size());
  CHECK(f.serialize() == makeFile(version, "Half-Life 2", {.hl = "Half Life One", .hl2 = "Half Life Two"}));
  CHECK(!throws([&] { checkOnlyAppChanged(withOne, f, 70); }));

  // Changing an existing sortas edits it in place.
  f.setSortAs(220, "HL2");
  CHECK(f.serialize() == makeFile(version, "Half-Life 2", {.hl = "Half Life One", .hl2 = "HL2"}));

  // Removing restores the app's original data; the table key stays.
  auto g = withOne;
  CHECK(g.removeSortAs(220));
  CHECK(!g.removeSortAs(220));
  CHECK(g.find(220)->rawBlob == original.find(220)->rawBlob);
  CHECK(g.find(220)->binaryHash == original.find(220)->binaryHash);
  CHECK(g.stringTable.size() == withOne.stringTable.size());

  CHECK(throws([&] { f.setSortAs(999, "x"); }));
}

// A file whose string table loses or reorders keys must be rejected, since
// that would change what other entries' indices point to.
void testCheckOnlyAppChangedTable() {
  const auto original = AppInfoFile::parse(makeFile(29));
  auto f = original;
  std::swap(f.stringTable[0], f.stringTable[1]);
  CHECK(throws([&] { checkOnlyAppChanged(original, f, 220); }));
  f = original;
  f.stringTable.pop_back();
  CHECK(throws([&] { checkOnlyAppChanged(original, f, 220); }));
}

// Fresh, empty directory under the system temp dir; never Steam's folder.
std::filesystem::path makeTempDir() {
  namespace fs = std::filesystem;
  const fs::path dir = fs::temp_directory_path() / ("appinfo_tests-" + std::to_string(::getpid()));
  fs::remove_all(dir);
  fs::create_directories(dir);
  return dir;
}

void testSafeReplace() {
  namespace fs = std::filesystem;
  const fs::path dir = makeTempDir();
  const fs::path target = dir / "appinfo.vdf";
  const auto before = makeFile(29);
  writeFile(target, before);
  fs::permissions(target, fs::perms::owner_all | fs::perms::group_read);

  auto f = AppInfoFile::parse(before);
  f.setName(70, "Half-Life (renamed)");
  const auto after = f.serialize();

  // Failed validation: original untouched, backup made, no temp file left.
  CHECK(throws([&] {
    shelfmark::safeReplace(target, after, {.validate = [](auto) { throw std::runtime_error("invalid"); }});
  }, "invalid"));
  CHECK(readFile(target) == before);

  // Failed beforeCommit (e.g. Steam started): same.
  CHECK(throws([&] {
    shelfmark::safeReplace(target, after, {.beforeCommit = [] { throw std::runtime_error("steam"); }});
  }, "steam"));
  CHECK(readFile(target) == before);

  // Success: target replaced, permissions kept, backup holds the old bytes.
  std::vector<std::uint8_t> validated;
  const auto backup = shelfmark::safeReplace(
      target, after, {.validate = [&](std::span<const std::uint8_t> b) { validated.assign(b.begin(), b.end()); }});
  CHECK(validated == after);
  CHECK(readFile(target) == after);
  CHECK(readFile(backup) == before);
  CHECK(fs::status(target).permissions() == (fs::perms::owner_all | fs::perms::group_read));

  std::size_t temps = 0, backups = 0;
  for (const auto& e : fs::directory_iterator(dir)) {
    const auto n = e.path().filename().string();
    if (n.starts_with(".appinfo.vdf.tmp")) ++temps;
    if (n.starts_with("appinfo.vdf.bak-")) ++backups;
  }
  CHECK(temps == 0);
  CHECK(backups == 3);  // one per attempt, none overwritten
  fs::remove_all(dir);
}

void testRejectsGarbage() {
  std::vector<std::uint8_t> junk = {1, 2, 3, 4, 5, 6, 7, 8};
  bool threw = false;
  try {
    AppInfoFile::parse(junk);
  } catch (const std::exception&) {
    threw = true;
  }
  CHECK(threw);

  auto truncated = makeFile(29);
  truncated.resize(truncated.size() / 2);
  threw = false;
  try {
    AppInfoFile::parse(truncated);
  } catch (const std::exception&) {
    threw = true;
  }
  CHECK(threw);
}

}  // namespace

int main() {
  testSha1();
  for (int v : {27, 28, 29}) testVersion(v);
  testTextVdfForHash();
  for (int v : {27, 28, 29}) testSetName(v);
  for (int v : {27, 28, 29}) testSortAs(v);
  testCheckOnlyAppChangedTable();
  testSafeReplace();
  testRejectsGarbage();

  if (failures) {
    std::cerr << failures << " check(s) failed\n";
    return EXIT_FAILURE;
  }
  std::cout << "all tests passed\n";
  return EXIT_SUCCESS;
}
