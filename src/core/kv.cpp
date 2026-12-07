#include "appinfo/kv.hpp"

#include <cstring>
#include <sstream>

#include "bytes.hpp"

namespace appinfo {
namespace {

using detail::ByteReader;
using detail::ByteWriter;

bool isTerminator(std::uint8_t t) {
  return t == static_cast<std::uint8_t>(KvType::End) ||
         t == static_cast<std::uint8_t>(KvType::EndAlt);
}

void parseChildren(ByteReader& r, KvNode& parent, const std::vector<std::string>* table) {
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
        parseChildren(r, node, table);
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
        r.fail("unknown KeyValues type 0x" + std::to_string(t));
    }
    parent.children.push_back(std::move(node));
  }
}

void writeChildren(ByteWriter& w, const KvNode& parent, bool indexedKeys) {
  for (const auto& node : parent.children) {
    w.put(static_cast<std::uint8_t>(node.type));

    if (indexedKeys) {
      // Adding brand-new keys would mean extending the string table; not needed for renaming.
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

}  // namespace

KvNode* KvNode::child(std::string_view k) {
  for (auto& c : children)
    if (c.key == k) return &c;
  return nullptr;
}

const KvNode* KvNode::child(std::string_view k) const {
  return const_cast<KvNode*>(this)->child(k);
}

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
  parseChildren(r, root, stringTable);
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

}  // namespace appinfo
