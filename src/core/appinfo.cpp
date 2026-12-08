// SPDX-License-Identifier: GPL-3.0-or-later
#include "appinfo/appinfo.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <stdexcept>

#include "bytes.hpp"

namespace appinfo {
namespace {

using detail::ByteReader;
using detail::ByteWriter;

Sha1Digest readDigest(ByteReader& r) {
  Sha1Digest d{};
  auto b = r.bytes(d.size());
  std::copy(b.begin(), b.end(), d.begin());
  return d;
}

// Bytes between the size field and the KV blob.
std::uint32_t entryHeaderSize(int version) {
  // infoState + lastUpdated + picsToken + textHash + changeNumber [+ binaryHash]
  return 4 + 4 + 8 + 20 + 4 + (version >= 28 ? 20 : 0);
}

}  // namespace

const std::string* AppEntry::name() const {
  const KvNode* n = data.findPath({"appinfo", "common", "name"});
  return (n && n->type == KvType::String) ? &n->value : nullptr;
}

AppInfoFile AppInfoFile::parse(std::span<const std::uint8_t> bytes) {
  ByteReader r(bytes);
  AppInfoFile f;

  const auto magic = r.read<std::uint32_t>();
  switch (magic) {
    case kMagicV27:
      f.version = 27;
      break;
    case kMagicV28:
      f.version = 28;
      break;
    case kMagicV29:
      f.version = 29;
      break;
    default: {
      char hex[11];
      std::snprintf(hex, sizeof hex, "0x%08x", magic);
      r.fail(std::string("unknown appinfo.vdf format ") + hex + " (supported: v27, v28, v29)");
    }
  }
  f.universe = r.read<std::uint32_t>();

  std::size_t tableOffset = 0;
  if (f.hasStringTable()) {
    const auto off = r.read<std::int64_t>();
    if (off < 0 || static_cast<std::size_t>(off) > bytes.size()) r.fail("bad string table offset");
    tableOffset = static_cast<std::size_t>(off);

    const std::size_t resume = r.pos();
    r.seek(tableOffset);
    const auto count = r.read<std::uint32_t>();
    f.stringTable.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) f.stringTable.push_back(r.cstring());
    if (!r.atEnd()) r.fail("trailing bytes after string table");
    r.seek(resume);
  }

  const std::uint32_t headerSize = entryHeaderSize(f.version);
  while (true) {
    const auto appId = r.read<std::uint32_t>();
    if (appId == 0) break;

    AppEntry e;
    e.appId = appId;
    const auto size = r.read<std::uint32_t>();
    if (size < headerSize) r.fail("entry " + std::to_string(appId) + " smaller than its header");

    e.infoState = r.read<std::uint32_t>();
    e.lastUpdated = r.read<std::uint32_t>();
    e.picsToken = r.read<std::uint64_t>();
    e.textHash = readDigest(r);
    e.changeNumber = r.read<std::uint32_t>();
    if (f.hasBinaryHash()) e.binaryHash = readDigest(r);

    auto blob = r.bytes(size - headerSize);
    e.rawBlob.assign(blob.begin(), blob.end());
    try {
      e.data = parseKv(blob, f.hasStringTable() ? &f.stringTable : nullptr);
    } catch (const std::exception& ex) {
      r.fail("entry " + std::to_string(appId) + ": " + ex.what());
    }
    f.apps.push_back(std::move(e));
  }

  if (f.hasStringTable()) {
    if (r.pos() != tableOffset) r.fail("unexpected bytes between end marker and string table");
  } else if (!r.atEnd()) {
    r.fail("trailing bytes after end marker");
  }
  return f;
}

AppInfoFile AppInfoFile::load(const std::filesystem::path& path) {
  const auto bytes = readFile(path);
  return parse(bytes);
}

std::vector<std::uint8_t> AppInfoFile::serialize() const {
  ByteWriter w;
  w.put(version == 27 ? kMagicV27 : version == 28 ? kMagicV28 : kMagicV29);
  w.put(universe);

  std::size_t tableOffsetPos = 0;
  if (hasStringTable()) {
    tableOffsetPos = w.size();
    w.put<std::int64_t>(0);  // patched below
  }

  const std::uint32_t headerSize = entryHeaderSize(version);
  for (const auto& e : apps) {
    const auto blob = writeKv(e.data, hasStringTable());
    w.put(e.appId);
    w.put(static_cast<std::uint32_t>(headerSize + blob.size()));
    w.put(e.infoState);
    w.put(e.lastUpdated);
    w.put(e.picsToken);
    w.bytes(e.textHash);
    w.put(e.changeNumber);
    if (hasBinaryHash()) w.bytes(e.binaryHash);
    w.bytes(blob);
  }
  w.put<std::uint32_t>(0);

  if (hasStringTable()) {
    w.patch(tableOffsetPos, static_cast<std::int64_t>(w.size()));
    w.put(static_cast<std::uint32_t>(stringTable.size()));
    for (const auto& s : stringTable) w.cstring(s);
  }
  return w.take();
}

AppEntry* AppInfoFile::find(std::uint32_t appId) {
  auto it = std::find_if(apps.begin(), apps.end(), [&](const AppEntry& e) { return e.appId == appId; });
  return it == apps.end() ? nullptr : &*it;
}

const AppEntry* AppInfoFile::find(std::uint32_t appId) const { return const_cast<AppInfoFile*>(this)->find(appId); }

namespace {

AppEntry& requireEntry(AppInfoFile& f, std::uint32_t appId) {
  AppEntry* e = f.find(appId);
  if (!e) throw std::runtime_error("app " + std::to_string(appId) + " not in appinfo.vdf");
  return *e;
}

KvNode& requireCommon(AppEntry& e) {
  KvNode* c = e.data.findPath({"appinfo", "common"});
  if (!c || c->type != KvType::Object)
    throw std::runtime_error("app " + std::to_string(e.appId) + " has no appinfo/common section");
  return *c;
}

void requireNoNul(std::string_view what, std::string_view s) {
  if (s.find('\0') != std::string_view::npos) throw std::runtime_error(std::string(what) + " contains a NUL byte");
}

}  // namespace

void AppInfoFile::setName(std::uint32_t appId, std::string name) {
  requireNoNul("name", name);
  AppEntry& e = requireEntry(*this, appId);
  KvNode* n = requireCommon(e).child("name");
  if (!n || n->type != KvType::String)
    throw std::runtime_error("app " + std::to_string(appId) + " has no appinfo/common/name string");
  n->value = std::move(name);
  rehash(e);
}

void AppInfoFile::setSortAs(std::uint32_t appId, std::string sortAs) {
  requireNoNul("sortas", sortAs);
  AppEntry& e = requireEntry(*this, appId);
  KvNode& common = requireCommon(e);
  if (KvNode* n = common.child("sortas")) {
    if (n->type != KvType::String)
      throw std::runtime_error("app " + std::to_string(appId) + " has a non-string appinfo/common/sortas");
    n->value = std::move(sortAs);
  } else {
    KvNode added;
    added.type = KvType::String;
    added.key = "sortas";
    if (hasStringTable()) added.keyIndex = internKey(added.key);
    added.value = std::move(sortAs);
    common.children.push_back(std::move(added));
  }
  rehash(e);
}

bool AppInfoFile::removeSortAs(std::uint32_t appId) {
  AppEntry& e = requireEntry(*this, appId);
  auto& kids = requireCommon(e).children;
  const auto it = std::find_if(kids.begin(), kids.end(), [](const KvNode& n) { return n.key == "sortas"; });
  if (it == kids.end()) return false;
  kids.erase(it);
  rehash(e);
  return true;
}

std::uint32_t AppInfoFile::internKey(std::string_view key) {
  if (!hasStringTable()) throw std::logic_error("internKey on a file without a string table");
  const auto it = std::find(stringTable.begin(), stringTable.end(), key);
  if (it != stringTable.end()) return static_cast<std::uint32_t>(it - stringTable.begin());
  stringTable.emplace_back(key);
  return static_cast<std::uint32_t>(stringTable.size() - 1);
}

void AppInfoFile::rehash(AppEntry& e) const {
  e.rawBlob = writeKv(e.data, hasStringTable());
  if (hasBinaryHash()) e.binaryHash = sha1(e.rawBlob);
  const std::string text = textVdfForHash(e.data);
  e.textHash = sha1({reinterpret_cast<const std::uint8_t*>(text.data()), text.size()});
}

void checkEncoding(const AppInfoFile& expected, std::span<const std::uint8_t> bytes) {
  const AppInfoFile got = AppInfoFile::parse(bytes);
  auto fail = [](const std::string& what) { throw std::runtime_error("new file differs: " + what); };
  if (got.version != expected.version) fail("version");
  if (got.universe != expected.universe) fail("universe");
  if (got.stringTable != expected.stringTable) fail("string table");
  if (got.apps.size() != expected.apps.size()) fail("app count");
  for (std::size_t i = 0; i < got.apps.size(); ++i) {
    const AppEntry& g = got.apps[i];
    const AppEntry& x = expected.apps[i];
    const std::string id = "app " + std::to_string(x.appId);
    if (g.appId != x.appId) fail("app order at index " + std::to_string(i));
    if (g.infoState != x.infoState || g.lastUpdated != x.lastUpdated || g.picsToken != x.picsToken ||
        g.changeNumber != x.changeNumber)
      fail(id + " header fields");
    if (g.textHash != x.textHash) fail(id + " text hash");
    if (got.hasBinaryHash() && g.binaryHash != x.binaryHash) fail(id + " binary hash");
    if (g.rawBlob != x.rawBlob) fail(id + " data");
    if (got.hasBinaryHash() && sha1(g.rawBlob) != g.binaryHash) fail(id + " binary hash does not match its data");
  }
}

void checkOnlyAppsChanged(const AppInfoFile& before, const AppInfoFile& after, const std::set<std::uint32_t>& appIds) {
  auto fail = [](const std::string& what) { throw std::logic_error("unexpected change: " + what); };
  if (after.version != before.version || after.universe != before.universe) fail("file header");
  if (after.stringTable.size() < before.stringTable.size() ||
      !std::equal(before.stringTable.begin(), before.stringTable.end(), after.stringTable.begin()))
    fail("existing string-table keys");
  if (after.apps.size() != before.apps.size()) fail("app count");
  for (std::size_t i = 0; i < before.apps.size(); ++i) {
    const AppEntry& b = before.apps[i];
    const AppEntry& a = after.apps[i];
    if (a.appId != b.appId) fail("app order");
    if (appIds.contains(a.appId)) continue;
    if (a.rawBlob != b.rawBlob || a.textHash != b.textHash || a.binaryHash != b.binaryHash ||
        a.infoState != b.infoState || a.lastUpdated != b.lastUpdated || a.picsToken != b.picsToken ||
        a.changeNumber != b.changeNumber)
      fail("app " + std::to_string(a.appId));
  }
}

std::vector<std::uint8_t> readFile(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) throw std::runtime_error("cannot open " + path.string());
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void writeFile(const std::filesystem::path& path, std::span<const std::uint8_t> bytes) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out) throw std::runtime_error("cannot write " + path.string());
  out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  if (!out) throw std::runtime_error("write failed for " + path.string());
}

std::filesystem::path defaultAppInfoPath() {
  namespace fs = std::filesystem;
  std::vector<fs::path> candidates;

#if defined(_WIN32)
  candidates.emplace_back("C:/Program Files (x86)/Steam/appcache/appinfo.vdf");
#else
  const char* home = std::getenv("HOME");
  const fs::path h = home ? home : "";
#if defined(__APPLE__)
  candidates.push_back(h / "Library/Application Support/Steam/appcache/appinfo.vdf");
#else
  candidates.push_back(h / ".local/share/Steam/appcache/appinfo.vdf");
  candidates.push_back(h / ".steam/steam/appcache/appinfo.vdf");
  candidates.push_back(h / ".var/app/com.valvesoftware.Steam/data/Steam/appcache/appinfo.vdf");
#endif
#endif

  for (const auto& c : candidates)
    if (fs::exists(c)) return c;
  return candidates.front();
}

}  // namespace appinfo
