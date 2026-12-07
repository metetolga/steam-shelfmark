// Builds tiny synthetic appinfo.vdf files (v27, v28, v29) by hand, then checks
// that the parser reads them correctly and the writer reproduces them exactly.
#include <cstdlib>
#include <iostream>
#include <string>

#include "appinfo/appinfo.hpp"
#include "bytes.hpp"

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

// appinfo { common { name "<name>"  gameid <int32>  rating <float> } }
std::vector<std::uint8_t> makeBlob(bool indexed, const std::string& name) {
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
  w.put<std::uint8_t>(0x08);  // end common
  w.put<std::uint8_t>(0x08);  // end appinfo
  w.put<std::uint8_t>(0x08);  // end root
  return w.take();
}

const std::vector<std::string> tableKeys = {"appinfo", "common", "name", "gameid", "rating"};

std::vector<std::uint8_t> makeFile(int version) {
  const bool indexed = version >= 29;
  ByteWriter w;
  w.put(version == 27 ? kMagicV27 : version == 28 ? kMagicV28 : kMagicV29);
  w.put<std::uint32_t>(1);  // universe
  std::size_t offPos = 0;
  if (indexed) {
    offPos = w.size();
    w.put<std::int64_t>(0);
  }

  const std::pair<std::uint32_t, std::string> apps[] = {{70, "Half-Life"}, {220, "Half-Life 2"}};
  for (const auto& [id, name] : apps) {
    const auto blob = makeBlob(indexed, name);
    const std::uint32_t header = 4 + 4 + 8 + 20 + 4 + (version >= 28 ? 20 : 0);
    w.put(id);
    w.put(static_cast<std::uint32_t>(header + blob.size()));
    w.put<std::uint32_t>(2);           // infoState
    w.put<std::uint32_t>(1700000000);  // lastUpdated
    w.put<std::uint64_t>(0);           // picsToken
    const auto text = textVdfForHash(parseKv(blob, indexed ? &tableKeys : nullptr));
    w.bytes(sha1({reinterpret_cast<const std::uint8_t*>(text.data()), text.size()}));
    w.put<std::uint32_t>(123456);      // changeNumber
    if (version >= 28) w.bytes(sha1(blob));
    w.bytes(blob);
  }
  w.put<std::uint32_t>(0);

  if (indexed) {
    w.patch(offPos, static_cast<std::int64_t>(w.size()));
    w.put(static_cast<std::uint32_t>(tableKeys.size()));
    for (const auto& k : tableKeys) w.cstring(k);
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
  testRejectsGarbage();

  if (failures) {
    std::cerr << failures << " check(s) failed\n";
    return EXIT_FAILURE;
  }
  std::cout << "all tests passed\n";
  return EXIT_SUCCESS;
}
