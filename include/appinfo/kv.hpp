// SPDX-License-Identifier: GPL-3.0-or-later
// Steam's binary KeyValues format, as embedded in each appinfo.vdf entry.
#pragma once

#include <cstdint>
#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace appinfo {

enum class KvType : std::uint8_t {
  Object = 0x00,
  String = 0x01,
  Int32 = 0x02,
  Float32 = 0x03,
  Pointer = 0x04,
  WideString = 0x05,
  Color = 0x06,
  UInt64 = 0x07,
  End = 0x08,
  Int64 = 0x0A,
  EndAlt = 0x0B,
};

struct KvNode {
  KvType type = KvType::Object;
  std::string key;

  // Newer files (v29+) store keys as indices into a shared string table.
  // We keep the original index so unchanged data writes back byte-for-byte.
  std::optional<std::uint32_t> keyIndex;

  // String: text without terminator. WideString: raw UTF-16 bytes.
  // Numeric types: raw little-endian bytes (kept exact, e.g. float bit patterns).
  std::string value;

  // Object only.
  std::vector<KvNode> children;
  std::uint8_t terminator = static_cast<std::uint8_t>(KvType::End);

  KvNode* child(std::string_view k);
  const KvNode* child(std::string_view k) const;

  // Walk nested objects, e.g. findPath({"appinfo", "common", "name"}).
  KvNode* findPath(std::initializer_list<std::string_view> path);
  const KvNode* findPath(std::initializer_list<std::string_view> path) const;
};

// Parse a whole KV blob. The returned root is an Object whose `key` is empty.
// Pass the file's string table for v29+ (indexed keys), or nullptr for inline keys.
KvNode parseKv(std::span<const std::uint8_t> blob, const std::vector<std::string>* stringTable);

// Encode a root produced by parseKv back to bytes.
std::vector<std::uint8_t> writeKv(const KvNode& root, bool indexedKeys);

// Human-readable dump in Valve's text-VDF style, for debugging.
std::string kvToText(const KvNode& root);

// The exact text whose SHA-1 is an entry's `textHash`. Tab-indented text VDF:
//   <tabs>"key"\t\t"value"\n        leaves
//   <tabs>"key"\n<tabs>{\n ... <tabs>}\n   objects
// Backslashes in keys and values are doubled; quotes are not escaped.
// Int32 values are printed as unsigned decimal.
// Floats are printed as "%f" (a guess; no real file has one). Throws
// std::runtime_error for wide-string, pointer and color values, which have
// no known text form.
std::string textVdfForHash(const KvNode& root);

}  // namespace appinfo
