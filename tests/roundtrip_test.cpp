// SPDX-License-Identifier: GPL-3.0-or-later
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
#include "check.hpp"
#include "fixtures.hpp"
#include "shelfmark/io.hpp"

using namespace appinfo;
using namespace fixtures;
using detail::ByteWriter;

namespace {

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
  w.put<std::uint8_t>(0x00);
  w.cstring("o");
  w.put<std::uint8_t>(0x08);
  w.put<std::uint8_t>(0x02);
  w.cstring("n");
  w.put<std::int32_t>(-1);
  w.put<std::uint8_t>(0x08);
  CHECK(textVdfForHash(parseKv(w.take(), nullptr)) == "\"o\"\n{\n}\n\"n\"\t\t\"4294967295\"\n");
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
  CHECK(throws(
      [&] { shelfmark::safeReplace(target, after, {.validate = [](auto) { throw std::runtime_error("invalid"); }}); },
      "invalid"));
  CHECK(readFile(target) == before);

  // Failed beforeCommit (e.g. Steam started): same.
  CHECK(throws(
      [&] { shelfmark::safeReplace(target, after, {.beforeCommit = [] { throw std::runtime_error("steam"); }}); },
      "steam"));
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

void testBackupPolicy() {
  namespace fs = std::filesystem;
  const fs::path dir = makeTempDir();
  const fs::path target = dir / "appinfo.vdf";
  const fs::path backups = dir / "backups";  // doesn't exist yet: created on first backup
  writeFile(target, makeFile(29));

  // Files that look similar must survive pruning.
  fs::create_directories(backups);
  const fs::path strangers[] = {backups / "appinfo.vdf.bak-notadate", backups / "other.vdf.bak-20260101-000000",
                                backups / "appinfo.vdf.bak-20260101-000000-x"};
  for (const auto& p : strangers) writeFile(p, std::vector<std::uint8_t>{1});
  // An old backup that should be pruned.
  writeFile(backups / "appinfo.vdf.bak-20000101-000000", std::vector<std::uint8_t>{2});

  std::vector<fs::path> made;
  for (int i = 0; i < 4; ++i) {
    auto f = AppInfoFile::parse(readFile(target));
    f.setName(70, "HL " + std::to_string(i));
    made.push_back(shelfmark::safeReplace(target, f.serialize(), {}, {.dir = backups, .keep = 2}));
    CHECK(made.back().parent_path() == backups);
  }
  // Newest two kept (the last two made), everything else of ours deleted.
  const auto left = shelfmark::listBackups(backups, "appinfo.vdf");
  CHECK(left.size() == 2);
  CHECK(left.size() == 2 && left[0] == made[3] && left[1] == made[2]);
  for (const auto& p : strangers) CHECK(fs::exists(p));
  CHECK(!fs::exists(backups / "appinfo.vdf.bak-20000101-000000"));
  // The newest backup holds the file as it was before the last write.
  CHECK(*AppInfoFile::parse(readFile(made[3])).find(70)->name() == "HL 2");

  // Ordering: same second, numeric suffixes (-10 after -2), newest first.
  const fs::path order = dir / "order";
  fs::create_directories(order);
  for (const char* n :
       {"x.bak-20260101-000000", "x.bak-20260101-000000-2", "x.bak-20260101-000000-10", "x.bak-20251231-235959"})
    writeFile(order / n, std::vector<std::uint8_t>{0});
  const auto sorted = shelfmark::listBackups(order, "x");
  CHECK(sorted.size() == 4);
  if (sorted.size() == 4) {
    CHECK(sorted[0].filename() == "x.bak-20260101-000000-10");
    CHECK(sorted[1].filename() == "x.bak-20260101-000000-2");
    CHECK(sorted[2].filename() == "x.bak-20260101-000000");
    CHECK(sorted[3].filename() == "x.bak-20251231-235959");
  }
  CHECK(shelfmark::listBackups(dir / "missing", "x").empty());
  fs::remove_all(dir);
}

void testAtomicWrite() {
  namespace fs = std::filesystem;
  const fs::path dir = makeTempDir();
  const fs::path target = dir / "a" / "b" / "overrides.json";  // parents don't exist yet
  const std::string one = "one", two = "two";
  auto bytes = [](const std::string& s) {
    return std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(s.data()), s.size());
  };

  // Validation fails on a new file: nothing is left behind.
  CHECK(throws(
      [&] { shelfmark::atomicWrite(target, bytes(one), {.validate = [](auto) { throw std::runtime_error("bad"); }}); },
      "bad"));
  CHECK(!fs::exists(target));

  shelfmark::atomicWrite(target, bytes(one));
  CHECK(readFile(target) == std::vector<std::uint8_t>(one.begin(), one.end()));
  CHECK(fs::status(target).permissions() ==
        (fs::perms::owner_read | fs::perms::owner_write | fs::perms::group_read | fs::perms::others_read));

  fs::permissions(target, fs::perms::owner_read | fs::perms::owner_write);
  shelfmark::atomicWrite(target, bytes(two));
  CHECK(readFile(target) == std::vector<std::uint8_t>(two.begin(), two.end()));
  CHECK(fs::status(target).permissions() == (fs::perms::owner_read | fs::perms::owner_write));

  std::size_t others = 0;  // no backups, no temp files
  for (const auto& e : fs::directory_iterator(target.parent_path())) others += e.path() != target;
  CHECK(others == 0);
  fs::remove_all(dir);
}

void testFileLock() {
  namespace fs = std::filesystem;
  using namespace std::chrono_literals;
  const fs::path dir = makeTempDir();
  const fs::path lockFile = dir / "nested" / ".lock";  // directory created on demand
  {
    shelfmark::FileLock held(lockFile, 0ms);
    CHECK(fs::exists(lockFile));
    // A second lock (a separate descriptor, as another process would have) waits, then gives up.
    const auto start = std::chrono::steady_clock::now();
    CHECK(throws([&] { shelfmark::FileLock second(lockFile, 150ms); }, "another steam-shelfmark"));
    CHECK(std::chrono::steady_clock::now() - start >= 150ms);
    // Moving keeps it held.
    shelfmark::FileLock moved(std::move(held));
    CHECK(throws([&] { shelfmark::FileLock second(lockFile, 0ms); }));
  }
  // Released on destruction.
  CHECK(!throws([&] { shelfmark::FileLock again(lockFile, 0ms); }));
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

// Clear errors for what the parser and the text hash can't handle.
void testKvLimits() {
  // An unknown type is named in hex.
  ByteWriter unknown;
  unknown.put<std::uint8_t>(0x0c);
  unknown.cstring("x");
  CHECK(throws([&] { parseKv(unknown.take(), nullptr); }, "unknown KeyValues type 0x0c"));

  // Nesting: 64 objects deep is fine, 65 is refused (not a stack overflow).
  auto nested = [](int depth) {
    ByteWriter w;
    for (int i = 0; i < depth; ++i) w.put<std::uint8_t>(0x00), w.cstring("o");
    for (int i = 0; i <= depth; ++i) w.put<std::uint8_t>(0x08);
    return w.take();
  };
  CHECK(!throws([&] { parseKv(nested(64), nullptr); }));
  CHECK(throws([&] { parseKv(nested(65), nullptr); }, "nested more than 64 objects deep"));
  CHECK(throws([&] { parseKv(nested(100000), nullptr); }, "nested more than 64"));

  // A wide string parses and writes back, but has no text form for the hash.
  ByteWriter wide;
  wide.put<std::uint8_t>(0x05);
  wide.cstring("title");
  wide.wideCstring(std::string("H\0i\0", 4));
  wide.put<std::uint8_t>(0x08);
  const auto bytes = wide.take();
  const auto root = parseKv(bytes, nullptr);
  CHECK(writeKv(root, false) == bytes);
  CHECK(throws([&] { (void)textVdfForHash(root); },
               "its key \"title\" holds a wide string value, which steam-shelfmark doesn't support"));
}

}  // namespace

int main() {
  testKvLimits();
  testSha1();
  for (int v : {27, 28, 29}) testVersion(v);
  testTextVdfForHash();
  for (int v : {27, 28, 29}) testSetName(v);
  for (int v : {27, 28, 29}) testSortAs(v);
  testCheckOnlyAppChangedTable();
  testSafeReplace();
  testAtomicWrite();
  testBackupPolicy();
  testFileLock();
  testRejectsGarbage();

  return testResult();
}
