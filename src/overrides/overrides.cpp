// SPDX-License-Identifier: GPL-3.0-or-later
#include "shelfmark/overrides.hpp"

#include <charconv>
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>

namespace shelfmark {
namespace {

using nlohmann::json;
using nlohmann::ordered_json;

[[noreturn]] void fail(const std::string& where, const std::string& what) { throw OverridesError(where + ": " + what); }

std::uint32_t parseAppId(const std::string& key) {
  std::uint32_t id = 0;
  const auto* end = key.data() + key.size();
  const auto [p, ec] = std::from_chars(key.data(), end, id);
  if (key.empty() || ec != std::errc() || p != end || id == 0)
    fail("/apps/" + key, "app id must be a positive decimal number");
  return id;
}

std::string requireText(const json& v, const std::string& where) {
  if (!v.is_string()) fail(where, "must be a string");
  auto s = v.get<std::string>();
  if (s.find('\0') != std::string::npos) fail(where, "must not contain a NUL character");
  return s;
}

Original parseOriginal(const json& obj, const char* key, const std::string& where, bool nullable) {
  Original o;
  const auto it = obj.find(key);
  if (it == obj.end()) return o;
  o.recorded = true;
  if (it->is_null()) {
    if (!nullable) fail(where + "/" + key, "must be a string");
    return o;
  }
  o.value = requireText(*it, where + "/" + key);
  return o;
}

void requireOnlyKeys(const json& obj, std::initializer_list<std::string_view> allowed, const std::string& where) {
  for (const auto& [k, v] : obj.items()) {
    bool ok = false;
    for (auto a : allowed) ok = ok || k == a;
    if (!ok) fail(where, "unknown key \"" + k + "\"");
  }
}

AppOverride parseApp(const json& obj, const std::string& where, int version) {
  if (!obj.is_object()) fail(where, "must be an object");
  if (version >= 3)
    requireOnlyKeys(obj, {"name", "sortas", "original", "pending", "restore", "replaces"}, where);
  else if (version == 2)
    requireOnlyKeys(obj, {"name", "sortas", "original", "pending", "restore"}, where);
  else
    requireOnlyKeys(obj, {"name", "sortas", "original"}, where);
  AppOverride a;
  if (const auto it = obj.find("name"); it != obj.end()) a.name = requireText(*it, where + "/name");
  if (const auto it = obj.find("sortas"); it != obj.end()) a.sortas = requireText(*it, where + "/sortas");
  if (a.empty()) fail(where, "needs \"name\" or \"sortas\"");
  if (const auto it = obj.find("original"); it != obj.end()) {
    if (!it->is_object()) fail(where + "/original", "must be an object");
    requireOnlyKeys(*it, {"name", "sortas"}, where + "/original");
    a.originalName = parseOriginal(*it, "name", where + "/original", /*nullable=*/false);
    a.originalSortas = parseOriginal(*it, "sortas", where + "/original", /*nullable=*/true);
  }
  if (const auto it = obj.find("pending"); it != obj.end()) {
    if (!it->is_boolean()) fail(where + "/pending", "must be true or false");
    a.pending = it->get<bool>();
  }
  if (const auto it = obj.find("restore"); it != obj.end()) {
    if (!it->is_array()) fail(where + "/restore", "must be a list of \"name\" and/or \"sortas\"");
    for (const auto& f : *it) {
      if (f == "name" && a.name)
        a.restoreName = true;
      else if (f == "sortas" && a.sortas)
        a.restoreSortas = true;
      else
        fail(where + "/restore", "can only list \"name\" and \"sortas\", and only fields this entry has");
    }
  }
  if (const auto it = obj.find("replaces"); it != obj.end()) {
    const std::string w = where + "/replaces";
    if (!it->is_object()) fail(w, "must be an object");
    requireOnlyKeys(*it, {"name", "sortas"}, w);
    if (!a.pending) fail(w, "only allowed with \"pending\": true");
    if (const auto f = it->find("name"); f != it->end()) {
      if (!a.name) fail(w + "/name", "the entry has no \"name\"");
      a.replacesName = requireText(*f, w + "/name");
    }
    if (const auto f = it->find("sortas"); f != it->end()) {
      if (!a.sortas) fail(w + "/sortas", "the entry has no \"sortas\"");
      a.replacesSortas = requireText(*f, w + "/sortas");
    }
  }
  return a;
}

}  // namespace

Overrides Overrides::parse(std::string_view text) {
  json root;
  try {
    root = json::parse(text);
  } catch (const json::parse_error& e) {
    throw OverridesError(std::string("not valid JSON: ") + e.what());
  }
  if (!root.is_object()) fail("/", "must be an object");
  requireOnlyKeys(root, {"version", "apps"}, "/");
  const auto version = root.find("version");
  if (version == root.end() || !version->is_number_integer() || version->get<int>() < kOldestVersion ||
      version->get<int>() > kVersion)
    fail("/version", "must be " + std::to_string(kOldestVersion) + " to " + std::to_string(kVersion) +
                         " (a newer steam-shelfmark wrote this file?)");
  const int fileVersion = version->get<int>();

  Overrides o;
  const auto apps = root.find("apps");
  if (apps == root.end()) return o;
  if (!apps->is_object()) fail("/apps", "must be an object");
  for (const auto& [key, value] : apps->items())
    o.apps.emplace(parseAppId(key), parseApp(value, "/apps/" + key, fileVersion));
  return o;
}

Overrides Overrides::load(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    if (!std::filesystem::exists(path)) return {};
    throw OverridesError("cannot open " + path.string());
  }
  const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
  try {
    return parse(text);
  } catch (const OverridesError& e) {
    throw OverridesError(path.string() + ": " + e.what());
  }
}

std::string Overrides::toJson() const {
  auto original = [](const Original& o) -> ordered_json {
    return o.value ? ordered_json(*o.value) : ordered_json(nullptr);
  };

  ordered_json apps = ordered_json::object();
  for (const auto& [id, a] : this->apps) {
    ordered_json e = ordered_json::object();
    if (a.name) e["name"] = *a.name;
    if (a.sortas) e["sortas"] = *a.sortas;
    ordered_json orig = ordered_json::object();
    if (a.originalName.recorded) orig["name"] = original(a.originalName);
    if (a.originalSortas.recorded) orig["sortas"] = original(a.originalSortas);
    if (!orig.empty()) e["original"] = std::move(orig);
    if (a.pending) e["pending"] = true;
    if (a.restoreName || a.restoreSortas) {
      ordered_json restore = ordered_json::array();
      if (a.restoreName) restore.push_back("name");
      if (a.restoreSortas) restore.push_back("sortas");
      e["restore"] = std::move(restore);
    }
    if (a.replacesName || a.replacesSortas) {
      ordered_json replaces = ordered_json::object();
      if (a.replacesName) replaces["name"] = *a.replacesName;
      if (a.replacesSortas) replaces["sortas"] = *a.replacesSortas;
      e["replaces"] = std::move(replaces);
    }
    apps[std::to_string(id)] = std::move(e);
  }
  ordered_json root = ordered_json::object();
  root["version"] = kVersion;
  root["apps"] = std::move(apps);
  try {
    return root.dump(2) + "\n";
  } catch (const ordered_json::type_error& e) {  // e.g. a Steam name that isn't valid UTF-8
    throw OverridesError(std::string("cannot write overrides as JSON: ") + e.what());
  }
}

}  // namespace shelfmark
