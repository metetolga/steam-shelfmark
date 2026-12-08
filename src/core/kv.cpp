// SPDX-License-Identifier: GPL-3.0-or-later
#include "appinfo/kv.hpp"

#include <cstdio>
#include <cstring>
#include <sstream>
#include <stdexcept>

#include "bytes.hpp"

namespace appinfo {
namespace {

using detail::ByteReader;
using detail::ByteWriter;

bool isTerminator(std::uint8_t t) {
  return t == static_cast<std::uint8_t>(KvType::End) || t == static_cast<std::uint8_t>(KvType::EndAlt);
}

// Real entries nest about 6 objects deep; a corrupt or crafted file could nest
// deep enough to overflow the stack, so parsing stops with an error instead.
constexpr int kMaxDepth = 64;

void parseChildren(ByteReader& r, KvNode& parent, const std::vector<std::string>* table, int depth) {
  if (depth > kMaxDepth) r.fail("KeyValues nested more than " + std::to_string(kMaxDepth) + " objects deep");
  while (true) {
    const auto t = r.read<std::uint8_t>();
    if (isTerminator(t)) {
      parent.terminator = t;
      return;
    }

    KvNode node;
    node.type = static_cast<KvType>(t);

    if (table) {
      const auto idx = r.read<std::uint32_t>();
      if (idx >= table->size()) r.fail("key index " + std::to_string(idx) + " outside string table");
      node.key = (*table)[idx];
      node.keyIndex = idx;
    } else {
      node.key = r.cstring();
    }

    switch (node.type) {
      case KvType::Object:
        parseChildren(r, node, table, depth + 1);
        break;
      case KvType::String:
        node.value = r.cstring();
        break;
      case KvType::WideString:
        node.value = r.wideCstring();
        break;
      case KvType::Int32:
      case KvType::Float32:
      case KvType::Pointer:
      case KvType::Color: {
        auto b = r.bytes(4);
        node.value.assign(reinterpret_cast<const char*>(b.data()), b.size());
        break;
      }
      case KvType::UInt64:
      case KvType::Int64: {
        auto b = r.bytes(8);
        node.value.assign(reinterpret_cast<const char*>(b.data()), b.size());
        break;
      }
      default:
        char hex[8];
        std::snprintf(hex, sizeof hex, "0x%02x", t);
        r.fail(std::string("unknown KeyValues type ") + hex);
    }
    parent.children.push_back(std::move(node));
  }
}

void writeChildren(ByteWriter& w, const KvNode& parent, bool indexedKeys) {
  for (const auto& node : parent.children) {
    w.put(static_cast<std::uint8_t>(node.type));

    if (indexedKeys) {
      // A key added in memory gets its index from AppInfoFile::internKey
      // (which appends to the string table) before the entry is written.
      if (!node.keyIndex) throw std::logic_error("key '" + node.key + "' has no string-table index");
      w.put(*node.keyIndex);
    } else {
      w.cstring(node.key);
    }

    switch (node.type) {
      case KvType::Object:
        writeChildren(w, node, indexedKeys);
        break;
      case KvType::String:
        w.cstring(node.value);
        break;
      case KvType::WideString:
        w.wideCstring(node.value);
        break;
      default:
        w.raw(node.value);  // numeric: raw bytes as read
        break;
    }
  }
  w.put(parent.terminator);
}

void toText(std::ostringstream& out, const KvNode& parent, int depth) {
  const std::string indent(depth * 2, ' ');
  for (const auto& n : parent.children) {
    out << indent << '"' << n.key << '"';
    switch (n.type) {
      case KvType::Object:
        out << "\n" << indent << "{\n";
        toText(out, n, depth + 1);
        out << indent << "}\n";
        break;
      case KvType::String:
        out << "  \"" << n.value << "\"\n";
        break;
      case KvType::Int32:
      case KvType::Pointer:
      case KvType::Color: {
        std::int32_t v;
        std::memcpy(&v, n.value.data(), 4);
        out << "  " << v << "\n";
        break;
      }
      case KvType::Float32: {
        float v;
        std::memcpy(&v, n.value.data(), 4);
        out << "  " << v << "\n";
        break;
      }
      case KvType::UInt64: {
        std::uint64_t v;
        std::memcpy(&v, n.value.data(), 8);
        out << "  " << v << "\n";
        break;
      }
      case KvType::Int64: {
        std::int64_t v;
        std::memcpy(&v, n.value.data(), 8);
        out << "  " << v << "\n";
        break;
      }
      default:
        out << "  <" << n.value.size() << " bytes>\n";
        break;
    }
  }
}

void appendEscaped(std::string& out, std::string_view s) {
  for (char c : s) {
    if (c == '\\') out += '\\';
    out += c;
  }
}

template <typename T>
T loadRaw(const std::string& bytes) {
  if (bytes.size() != sizeof(T)) throw std::logic_error("numeric KeyValues value has wrong width");
  T v;
  std::memcpy(&v, bytes.data(), sizeof(T));
  return v;
}

const char* typeName(KvType t) {
  switch (t) {
    case KvType::Pointer:
      return "pointer";
    case KvType::WideString:
      return "wide string";
    case KvType::Color:
      return "color";
    default:
      return "unknown";
  }
}

// Leaf value as text. String and Int32 are confirmed against real hashes;
// 64-bit integers are plain decimal too. Float is a guess ("%f", as
// std::to_string prints it): no real file has one, but the test files do, and
// Steam doesn't appear to check the text hash (see CLAUDE.md). Wide strings,
// pointers and colors have no text form we could defend, so they're refused
// with a clear message instead of a guessed hash.
std::string leafText(const KvNode& n) {
  switch (n.type) {
    case KvType::String:
      return n.value;
    case KvType::Int32:
      return std::to_string(loadRaw<std::uint32_t>(n.value));
    case KvType::Float32:
      return std::to_string(loadRaw<float>(n.value));
    case KvType::UInt64:
      return std::to_string(loadRaw<std::uint64_t>(n.value));
    case KvType::Int64:
      return std::to_string(loadRaw<std::int64_t>(n.value));
    default:
      throw std::runtime_error("can't compute this app's text hash: its key \"" + n.key + "\" holds a " +
                               typeName(n.type) + " value, which steam-shelfmark doesn't support");
  }
}

void hashText(std::string& out, const KvNode& parent, std::size_t depth) {
  const std::string tabs(depth, '\t');
  for (const auto& n : parent.children) {
    out += tabs;
    out += '"';
    appendEscaped(out, n.key);
    out += '"';
    if (n.type == KvType::Object) {
      out += '\n';
      out += tabs;
      out += "{\n";
      hashText(out, n, depth + 1);
      out += tabs;
      out += "}\n";
    } else {
      out += "\t\t\"";
      appendEscaped(out, leafText(n));
      out += "\"\n";
    }
  }
}

}  // namespace

KvNode* KvNode::child(std::string_view k) {
  for (auto& c : children)
    if (c.key == k) return &c;
  return nullptr;
}

const KvNode* KvNode::child(std::string_view k) const { return const_cast<KvNode*>(this)->child(k); }

KvNode* KvNode::findPath(std::initializer_list<std::string_view> path) {
  KvNode* cur = this;
  for (auto k : path) {
    if (!cur || cur->type != KvType::Object) return nullptr;
    cur = cur->child(k);
  }
  return cur;
}

const KvNode* KvNode::findPath(std::initializer_list<std::string_view> path) const {
  return const_cast<KvNode*>(this)->findPath(path);
}

KvNode parseKv(std::span<const std::uint8_t> blob, const std::vector<std::string>* stringTable) {
  ByteReader r(blob);
  KvNode root;
  parseChildren(r, root, stringTable, 0);
  if (!r.atEnd()) r.fail("trailing bytes after KeyValues root");
  return root;
}

std::vector<std::uint8_t> writeKv(const KvNode& root, bool indexedKeys) {
  ByteWriter w;
  writeChildren(w, root, indexedKeys);
  return w.take();
}

std::string kvToText(const KvNode& root) {
  std::ostringstream out;
  toText(out, root, 0);
  return out.str();
}

std::string textVdfForHash(const KvNode& root) {
  std::string out;
  hashText(out, root, 0);
  return out;
}

}  // namespace appinfo
