// SPDX-License-Identifier: GPL-3.0-or-later
// The overrides file: parsing, validation errors, and writing it back.
#include <unistd.h>

#include <filesystem>
#include <fstream>

#include "check.hpp"
#include "shelfmark/overrides.hpp"

using shelfmark::AppOverride;
using shelfmark::Overrides;

namespace {

// The exact text toJson must produce: written out by hand, not by the code under test.
const char* const kFull = R"({
  "version": 3,
  "apps": {
    "70": {
      "sortas": "Half Life One",
      "original": {
        "sortas": null
      },
      "pending": true,
      "replaces": {
        "sortas": "ZZZ "
      }
    },
    "1086940": {
      "name": "Baldur's Gate 3 [x]",
      "sortas": "ZZZ Baldur's Gate 3",
      "original": {
        "name": "Baldur's Gate 3",
        "sortas": null
      },
      "pending": true,
      "restore": [
        "name",
        "sortas"
      ]
    },
    "2934770": {
      "name": "ツール \"Toolkit\" \\ ü"
    }
  }
}
)";

void testParse() {
  const auto o = Overrides::parse(kFull);
  CHECK(o.apps.size() == 3);

  const AppOverride& bg3 = o.apps.at(1086940);
  CHECK(bg3.name == "Baldur's Gate 3 [x]");
  CHECK(bg3.sortas == "ZZZ Baldur's Gate 3");
  CHECK(bg3.originalName.recorded && bg3.originalName.value == "Baldur's Gate 3");
  CHECK(bg3.originalSortas.recorded && !bg3.originalSortas.value);  // null: Steam had none

  const AppOverride& hl = o.apps.at(70);
  CHECK(!hl.name && hl.sortas == "Half Life One");
  CHECK(!hl.originalName.recorded);
  CHECK(hl.pending && !hl.restoreName && !hl.restoreSortas);
  CHECK(hl.replacesSortas == "ZZZ " && !hl.replacesName && !bg3.replacesName && !bg3.replacesSortas);
  CHECK(bg3.pending && bg3.restoreName && bg3.restoreSortas);

  // UTF-8 and escapes decode to the raw bytes Steam stores.
  const AppOverride& tool = o.apps.at(2934770);
  CHECK(!tool.pending && !tool.restoreName);
  CHECK(tool.name == "\xE3\x83\x84\xE3\x83\xBC\xE3\x83\xAB \"Toolkit\" \\ \xC3\xBC");
  CHECK(!tool.originalName.recorded && !tool.originalSortas.recorded);

  // \u escapes, including a surrogate pair, give the same UTF-8.
  const auto esc = Overrides::parse(R"({"version":1,"apps":{"5":{"name":"ü🎮"}}})");
  CHECK(esc.apps.at(5).name == "\xC3\xBC\xF0\x9F\x8E\xAE");

  CHECK(Overrides::parse(R"({"version":1})").apps.empty());

  // A version-1 file (0.1.x) reads fine and is written back as version 3.
  const auto v1 =
      Overrides::parse(R"({"version": 1, "apps": {"70": {"name": "X", "original": {"name": "Half-Life"}}}})");
  CHECK(v1.apps.at(70).name == "X" && !v1.apps.at(70).pending);
  CHECK(v1.toJson().find("\"version\": 3") != std::string::npos);
  CHECK(Overrides::parse(R"({"version":1,"apps":{}})").apps.empty());
}

void testWrite() {
  // Written in app-id order (70 < 1086940 < 2934770, not string order),
  // UTF-8 kept raw, quotes and backslashes escaped.
  const auto o = Overrides::parse(kFull);
  CHECK(o.toJson() == kFull);
  CHECK(Overrides::parse(o.toJson()).toJson() == kFull);

  CHECK(Overrides{}.toJson() == "{\n  \"version\": 3,\n  \"apps\": {}\n}\n");

  // A name that isn't valid UTF-8 (possible from Steam) is reported, not mangled.
  Overrides bad;
  bad.apps[5].name = "\xFF";
  CHECK(throws([&] { (void)bad.toJson(); }, "cannot write overrides as JSON"));
}

void testErrors() {
  auto rejects = [](const char* json, const char* contains) {
    return throws([&] { Overrides::parse(json); }, contains);
  };
  CHECK(rejects("{", "not valid JSON"));
  CHECK(rejects("[]", "/: must be an object"));
  CHECK(rejects(R"({"apps":{}})", "/version"));
  CHECK(rejects(R"({"version":4})", "/version: must be 1 to 3 (a newer steam-shelfmark wrote this file?)"));
  CHECK(rejects(R"({"version":0})", "/version: must be 1 to 3"));
  CHECK(rejects(R"({"version":2,"apps":{"70":{"name":"x","pending":true,"replaces":{"name":"y"}}}})",
                "unknown key \"replaces\""));
  CHECK(rejects(R"({"version":3,"apps":{"70":{"name":"x","replaces":{"name":"y"}}}})",
                "/apps/70/replaces: only allowed with \"pending\": true"));
  CHECK(rejects(R"({"version":3,"apps":{"70":{"name":"x","pending":true,"replaces":{"sortas":"y"}}}})",
                "/apps/70/replaces/sortas: the entry has no \"sortas\""));
  CHECK(rejects(R"({"version":3,"apps":{"70":{"name":"x","pending":true,"replaces":{"name":1}}}})",
                "/apps/70/replaces/name: must be a string"));
  CHECK(rejects(R"({"version":3,"apps":{"70":{"name":"x","pending":true,"replaces":["name"]}}})",
                "/apps/70/replaces: must be an object"));
  CHECK(rejects(R"({"version":3,"apps":{"70":{"name":"x","pending":true,"replaces":{"type":"y"}}}})",
                "unknown key \"type\""));
  CHECK(rejects(R"({"version":1,"apps":{"70":{"name":"x","pending":true}}})", "unknown key \"pending\""));
  CHECK(rejects(R"({"version":2,"apps":{"70":{"name":"x","pending":1}}})", "/apps/70/pending: must be true or false"));
  CHECK(rejects(R"({"version":2,"apps":{"70":{"name":"x","restore":"name"}}})", "/apps/70/restore: must be a list"));
  CHECK(rejects(R"({"version":2,"apps":{"70":{"name":"x","restore":["sortas"]}}})", "only fields this entry has"));
  CHECK(rejects(R"({"version":2,"apps":{"70":{"name":"x","restore":["type"]}}})", "/apps/70/restore"));
  CHECK(rejects(R"({"version":2,"extra":0})", "unknown key \"extra\""));
  CHECK(rejects(R"({"version":1,"apps":[]})", "/apps: must be an object"));
  CHECK(rejects(R"({"version":1,"apps":{"abc":{"name":"x"}}})", "/apps/abc: app id"));
  CHECK(rejects(R"({"version":1,"apps":{"0":{"name":"x"}}})", "/apps/0: app id"));
  CHECK(rejects(R"({"version":1,"apps":{"-1":{"name":"x"}}})", "/apps/-1: app id"));
  CHECK(rejects(R"({"version":1,"apps":{"4294967296":{"name":"x"}}})", "app id"));
  CHECK(rejects(R"({"version":1,"apps":{"70":{}}})", "/apps/70: needs \"name\" or \"sortas\""));
  CHECK(rejects(R"({"version":1,"apps":{"70":{"name":7}}})", "/apps/70/name: must be a string"));
  CHECK(rejects(R"({"version":1,"apps":{"70":{"name":"a\u0000b"}}})", "NUL"));
  CHECK(rejects(R"({"version":1,"apps":{"70":{"nmae":"x"}}})", "unknown key \"nmae\""));
  CHECK(rejects(R"({"version":1,"apps":{"70":{"name":"x","original":{"name":null}}}})",
                "/apps/70/original/name: must be a string"));
  CHECK(rejects(R"({"version":1,"apps":{"70":{"name":"x","original":{"foo":1}}}})", "unknown key \"foo\""));
}

void testLoad() {
  namespace fs = std::filesystem;
  const fs::path dir = fs::temp_directory_path() / ("overrides_tests-" + std::to_string(::getpid()));
  fs::remove_all(dir);
  fs::create_directories(dir);

  CHECK(Overrides::load(dir / "missing.json").apps.empty());  // no file yet: no overrides

  const fs::path p = dir / "overrides.json";
  std::ofstream(p) << kFull;
  CHECK(Overrides::load(p).apps.size() == 3);

  std::ofstream(p) << R"({"version":1,"apps":{"70":{}}})";
  CHECK(throws([&] { Overrides::load(p); }, "overrides.json: /apps/70"));  // error names the file
  fs::remove_all(dir);
}

}  // namespace

int main() {
  testParse();
  testWrite();
  testErrors();
  testLoad();
  return testResult();
}
