// SPDX-License-Identifier: GPL-3.0-or-later
// Synthetic appinfo.vdf files built byte by byte, independently of the writer
// under test. Each app's KV data is:
//   appinfo { common { name "<name>"  gameid 4242  rating 4.5  [type "<t>"]  [sortas "<s>"] } }
// v29 files index keys into a string table: "type" and then "sortas" are
// appended only if some app has one ("sortas" last, as set-sortas appends it).
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "appinfo/appinfo.hpp"
#include "bytes.hpp"

namespace fixtures {

using appinfo::detail::ByteWriter;

inline const std::vector<std::string> tableKeys = {"appinfo", "common", "name", "gameid", "rating"};

inline std::vector<std::uint8_t> makeBlob(bool indexed, const std::string& name,
                                          const std::optional<std::string>& sortas = std::nullopt,
                                          const std::optional<std::string>& type = std::nullopt,
                                          std::uint32_t typeIndex = 0, std::uint32_t sortasIndex = 5) {
  ByteWriter w;
  auto key = [&](std::uint32_t idx, const char* text) {
    if (indexed)
      w.put(idx);
    else
      w.cstring(text);
  };
  w.put<std::uint8_t>(0x00);
  key(0, "appinfo");
  w.put<std::uint8_t>(0x00);
  key(1, "common");
  w.put<std::uint8_t>(0x01);
  key(2, "name");
  w.cstring(name);
  w.put<std::uint8_t>(0x02);
  key(3, "gameid");
  w.put<std::int32_t>(4242);
  w.put<std::uint8_t>(0x03);
  key(4, "rating");
  w.put<float>(4.5f);
  if (type) {
    w.put<std::uint8_t>(0x01);
    key(typeIndex, "type");
    w.cstring(*type);
  }
  if (sortas) {
    w.put<std::uint8_t>(0x01);
    key(sortasIndex, "sortas");
    w.cstring(*sortas);
  }
  w.put<std::uint8_t>(0x08);  // end common
  w.put<std::uint8_t>(0x08);  // end appinfo
  w.put<std::uint8_t>(0x08);  // end root
  return w.take();
}

struct App {
  std::uint32_t id;
  std::string name;
  std::optional<std::string> sortas = std::nullopt;
  std::uint32_t changeNumber = 123456;
  std::optional<std::string> type = std::nullopt;
};

// `withSortasKey` forces "sortas" into the v29 string table even when no app
// uses it (as after an edit was removed again).
inline std::vector<std::uint8_t> makeFileWith(int version, const std::vector<App>& apps, bool withSortasKey = false) {
  using namespace appinfo;
  const bool indexed = version >= 29;
  auto keys = tableKeys;
  bool anySortas = withSortasKey, anyType = false;
  for (const auto& a : apps) anySortas = anySortas || a.sortas.has_value(), anyType = anyType || a.type.has_value();
  const auto typeIndex = static_cast<std::uint32_t>(keys.size());
  if (anyType) keys.push_back("type");
  const auto sortasIndex = static_cast<std::uint32_t>(keys.size());
  if (anySortas) keys.push_back("sortas");

  ByteWriter w;
  w.put(version == 27 ? kMagicV27 : version == 28 ? kMagicV28 : kMagicV29);
  w.put<std::uint32_t>(1);  // universe
  std::size_t offPos = 0;
  if (indexed) {
    offPos = w.size();
    w.put<std::int64_t>(0);
  }

  for (const auto& a : apps) {
    const auto blob = makeBlob(indexed, a.name, a.sortas, a.type, typeIndex, sortasIndex);
    const std::uint32_t header = 4 + 4 + 8 + 20 + 4 + (version >= 28 ? 20 : 0);
    w.put(a.id);
    w.put(static_cast<std::uint32_t>(header + blob.size()));
    w.put<std::uint32_t>(2);           // infoState
    w.put<std::uint32_t>(1700000000);  // lastUpdated
    w.put<std::uint64_t>(0);           // picsToken
    const auto text = textVdfForHash(parseKv(blob, indexed ? &keys : nullptr));
    w.bytes(sha1({reinterpret_cast<const std::uint8_t*>(text.data()), text.size()}));
    w.put(a.changeNumber);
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

struct Sorts {
  std::optional<std::string> hl, hl2;
};

// Three apps with types, for filtering: two games (types spelled as Steam
// does, "game" and "Game"), a demo and a tool.
inline std::vector<std::uint8_t> makeMixedFile(int version) {
  return makeFileWith(version, {{.id = 7, .name = "Steam Client", .type = "Tool"},
                                {.id = 70, .name = "Half-Life", .type = "game"},
                                {.id = 220, .name = "Half-Life 2", .type = "Game"},
                                {.id = 380, .name = "HL2 Episode One Demo", .type = "Demo"}});
}

// The two-app file most tests use: 70 "Half-Life", 220 "Half-Life 2".
inline std::vector<std::uint8_t> makeFile(int version, const std::string& hl2Name = "Half-Life 2",
                                          const Sorts& sorts = {}) {
  return makeFileWith(version, {{70, "Half-Life", sorts.hl}, {220, hl2Name, sorts.hl2}});
}

}  // namespace fixtures
