// SPDX-License-Identifier: GPL-3.0-or-later
// applyOverrides / revertOverride on synthetic files. Expected results are
// built independently with fixtures::makeFileWith.
#include "shelfmark/apply.hpp"
#include "check.hpp"
#include "fixtures.hpp"

using namespace appinfo;
using namespace fixtures;
using namespace shelfmark;

namespace {

AppInfoFile parse(const std::vector<std::uint8_t>& bytes) { return AppInfoFile::parse(bytes); }

// One override for 220: new name and sortas, originals not recorded yet.
Overrides hl2Override() {
  Overrides o;
  o.apps[220].name = "HL2 (mine)";
  o.apps[220].sortas = "AAA HL2";
  return o;
}

const AppApplyResult& resultFor(const ApplyReport& r, std::uint32_t id) {
  for (const auto& a : r.apps)
    if (a.appId == id) return a;
  throw std::logic_error("no result for app " + std::to_string(id));
}

void testFirstApply(int v) {
  const auto before = parse(makeFile(v));
  auto file = before;
  auto o = hl2Override();

  const auto r = applyOverrides(file, o);
  CHECK(r.fileChanged && r.overridesChanged);
  CHECK(resultFor(r, 220).status == ApplyStatus::Applied);
  CHECK(resultFor(r, 220).originalUpdated);
  CHECK(file.serialize() == makeFile(v, "HL2 (mine)", {.hl2 = "AAA HL2"}));
  CHECK(!throws([&] { checkOnlyAppsChanged(before, file, {220}); }));

  // Originals recorded: the old name, and "no sortas".
  const auto& ov = o.apps.at(220);
  CHECK(ov.originalName.recorded && ov.originalName.value == "Half-Life 2");
  CHECK(ov.originalSortas.recorded && !ov.originalSortas.value);

  // Applying again changes nothing.
  const auto again = file.serialize();
  const auto r2 = applyOverrides(file, o);
  CHECK(!r2.fileChanged && !r2.overridesChanged);
  CHECK(resultFor(r2, 220).status == ApplyStatus::AlreadyApplied);
  CHECK(file.serialize() == again);
}

void testSteamOverwrote(int v) {
  // After a first apply, Steam refreshed app 220: original name back, no
  // sortas, and a newer change number. Apply restores our edit and keeps
  // Steam's header (change number) as is.
  auto o = hl2Override();
  {
    auto file = parse(makeFile(v));
    applyOverrides(file, o);
  }
  auto refreshed = parse(makeFileWith(v, {{70, "Half-Life"}, {220, "Half-Life 2", {}, 999}}));
  const auto r = applyOverrides(refreshed, o);
  CHECK(resultFor(r, 220).status == ApplyStatus::Applied);
  CHECK(!resultFor(r, 220).originalUpdated);  // Steam's value is the recorded original
  CHECK(!r.overridesChanged);
  CHECK(refreshed.serialize() == makeFileWith(v, {{70, "Half-Life"}, {220, "HL2 (mine)", "AAA HL2", 999}}));
}

void testValveRenamed(int v) {
  // Valve renamed 220 since our first apply: that becomes the new original.
  auto o = hl2Override();
  {
    auto file = parse(makeFile(v));
    applyOverrides(file, o);
  }
  auto renamed = parse(makeFileWith(v, {{70, "Half-Life"}, {220, "Half-Life 2: Remastered", {}, 1000}}));
  const auto r = applyOverrides(renamed, o);
  CHECK(resultFor(r, 220).status == ApplyStatus::Applied);
  CHECK(resultFor(r, 220).originalUpdated && r.overridesChanged);
  CHECK(o.apps.at(220).originalName.value == "Half-Life 2: Remastered");
  CHECK(o.apps.at(220).originalSortas.recorded && !o.apps.at(220).originalSortas.value);
  CHECK(*renamed.find(220)->name() == "HL2 (mine)");
}

void testMissingAndPartial(int v) {
  // 999 isn't in the file: reported, kept, and the other override still applies.
  auto o = hl2Override();
  o.apps[999].name = "Ghost";
  auto file = parse(makeFile(v));
  const auto r = applyOverrides(file, o);
  CHECK(r.apps.size() == 2);
  CHECK(resultFor(r, 999).status == ApplyStatus::MissingApp);
  CHECK(resultFor(r, 220).status == ApplyStatus::Applied);
  CHECK(o.apps.contains(999) && !o.apps.at(999).originalName.recorded);
  CHECK(file.serialize() == makeFile(v, "HL2 (mine)", {.hl2 = "AAA HL2"}));
}

void testHandWrittenAlreadyApplied(int v) {
  // An entry written by hand for a value the file already has: the true
  // original is unknown, so it must stay unrecorded (not become our own value).
  Overrides o;
  o.apps[70].name = "Half-Life";
  auto file = parse(makeFile(v));
  const auto r = applyOverrides(file, o);
  CHECK(resultFor(r, 70).status == ApplyStatus::AlreadyApplied);
  CHECK(!o.apps.at(70).originalName.recorded);
  CHECK(!r.fileChanged && !r.overridesChanged);
}

KvNode node(AppInfoFile& f, KvType type, const char* key, std::string value = {}) {
  KvNode n;
  n.type = type;
  n.key = key;
  if (f.hasStringTable()) n.keyIndex = f.internKey(key);
  n.value = std::move(value);
  return n;
}

void testFailedAppLeavesEverythingAlone(int v) {
  // App 5: common { name "Odd"  sortas <int32> }. Overriding both: the name
  // edit succeeds, then the sortas edit fails (not a string). The app must be
  // reported Failed with its entry, the string table and its override all as
  // before, while app 220 is still applied.
  auto file = parse(makeFile(v));
  AppEntry odd = file.apps.front();
  odd.appId = 5;
  KvNode common = node(file, KvType::Object, "common");
  common.children.push_back(node(file, KvType::String, "name", "Odd"));
  common.children.push_back(node(file, KvType::Int32, "sortas", std::string(4, '\0')));
  KvNode appinfoNode = node(file, KvType::Object, "appinfo");
  appinfoNode.children.push_back(std::move(common));
  odd.data = KvNode{};
  odd.data.children.push_back(std::move(appinfoNode));
  file.rehash(odd);
  file.apps.insert(file.apps.begin(), odd);
  const auto before = file;

  Overrides o = hl2Override();
  o.apps[5].name = "Renamed";
  o.apps[5].sortas = "x";
  const auto r = applyOverrides(file, o);
  CHECK(resultFor(r, 5).status == ApplyStatus::Failed);
  CHECK(resultFor(r, 5).error.find("sortas") != std::string::npos);
  CHECK(!o.apps.at(5).originalName.recorded && !o.apps.at(5).originalSortas.recorded);
  CHECK(file.find(5)->rawBlob == before.find(5)->rawBlob);
  CHECK(*file.find(5)->name() == "Odd");
  CHECK(file.find(5)->binaryHash == before.find(5)->binaryHash);
  CHECK(resultFor(r, 220).status == ApplyStatus::Applied);
  CHECK(!throws([&] { checkOnlyAppsChanged(before, file, {220}); }));
}

void testRevert(int v) {
  const auto original = parse(makeFile(v));
  auto file = original;
  auto o = hl2Override();
  applyOverrides(file, o);

  // Name only first, then sortas.
  CHECK(revertOverride(file, 220, o.apps.at(220), {.name = true, .sortas = false}));
  CHECK(*file.find(220)->name() == "Half-Life 2");
  CHECK(file.find(220)->data.findPath({"appinfo", "common", "sortas"}) != nullptr);
  CHECK(revertOverride(file, 220, o.apps.at(220), {.name = false, .sortas = true}));
  CHECK(file.find(220)->rawBlob == original.find(220)->rawBlob);
  // The appended "sortas" key stays in a v29 table; otherwise the file is the original.
  CHECK(file.serialize() == makeFileWith(v, {{70, "Half-Life"}, {220, "Half-Life 2"}}, /*withSortasKey=*/true));
  CHECK(!revertOverride(file, 220, o.apps.at(220)));  // nothing left to revert

  // Valve renamed it meanwhile: revert must not clobber the new name.
  auto renamed = parse(makeFileWith(v, {{70, "Half-Life"}, {220, "Half-Life 2: Remastered"}}));
  CHECK(!revertOverride(renamed, 220, o.apps.at(220)));
  CHECK(*renamed.find(220)->name() == "Half-Life 2: Remastered");

  // No recorded original: nothing to revert to.
  Overrides unknown;
  unknown.apps[70].name = "Half-Life";
  auto f2 = parse(makeFile(v));
  CHECK(!revertOverride(f2, 70, unknown.apps.at(70)));
  CHECK(!revertOverride(f2, 999, unknown.apps.at(70)));  // missing app
}

void testPending(int v) {
  // A pending edit that gets applied is no longer pending.
  auto o = hl2Override();
  o.apps[220].pending = true;
  auto file = parse(makeFile(v));
  auto r = applyOverrides(file, o);
  CHECK(resultFor(r, 220).status == ApplyStatus::Applied);
  CHECK(!o.apps.at(220).pending && r.overridesChanged);

  // Pending, but the file already has the values: just no longer pending.
  o.apps[220].pending = true;
  r = applyOverrides(file, o);
  CHECK(resultFor(r, 220).status == ApplyStatus::AlreadyApplied);
  CHECK(!o.apps.at(220).pending && r.overridesChanged && !r.fileChanged);

  // A pending edit for an app that isn't in the file stays pending.
  Overrides ghost;
  ghost.apps[999].name = "Ghost";
  ghost.apps[999].pending = true;
  r = applyOverrides(file, ghost);
  CHECK(resultFor(r, 999).status == ApplyStatus::MissingApp && ghost.apps.at(999).pending);

  // A failed app stays pending too.
  Overrides bad;
  bad.apps[70].name = std::string("a\0b", 3);
  bad.apps[70].pending = true;
  r = applyOverrides(file, bad);
  CHECK(resultFor(r, 70).status == ApplyStatus::Failed && bad.apps.at(70).pending);
}

void testQueuedRestore(int v) {
  const auto original = parse(makeFile(v));
  auto file = original;
  auto o = hl2Override();
  applyOverrides(file, o);  // in effect: name + sortas, originals recorded

  // Queue restoring the sortas (as remove --save-only does).
  o.apps[220].restoreSortas = true;
  o.apps[220].pending = true;
  auto r = applyOverrides(file, o);
  CHECK(resultFor(r, 220).status == ApplyStatus::Applied && resultFor(r, 220).restored);
  CHECK(!resultFor(r, 220).dropped);
  CHECK(file.find(220)->data.findPath({"appinfo", "common", "sortas"}) == nullptr);
  CHECK(*file.find(220)->name() == "HL2 (mine)");
  CHECK(o.apps.at(220).name && !o.apps.at(220).sortas && !o.apps.at(220).originalSortas.recorded);
  CHECK(!o.apps.at(220).pending && !o.apps.at(220).restoreSortas);

  // Then the name: nothing is left, so the override is removed.
  o.apps[220].restoreName = true;
  r = applyOverrides(file, o);
  CHECK(resultFor(r, 220).restored && resultFor(r, 220).dropped);
  CHECK(!o.apps.contains(220));
  CHECK(file.find(220)->rawBlob == original.find(220)->rawBlob);
  CHECK(file.serialize() == makeFileWith(v, {{70, "Half-Life"}, {220, "Half-Life 2"}}, /*withSortasKey=*/true));

  // Steam already replaced our value: nothing to put back, the field is still dropped.
  auto o2 = hl2Override();
  auto f2 = parse(makeFile(v));
  applyOverrides(f2, o2);
  f2 = parse(makeFileWith(v, {{70, "Half-Life"}, {220, "Half-Life 2: Remastered", {}, 999}}));
  o2.apps[220].restoreName = o2.apps[220].restoreSortas = true;
  r = applyOverrides(f2, o2);
  CHECK(resultFor(r, 220).dropped && !o2.apps.contains(220));
  CHECK(*f2.find(220)->name() == "Half-Life 2: Remastered");
}

// A pending edit replacing an earlier one of ours: the earlier value in the
// file is ours, not Valve's, so it never becomes the original.
void testReplacesOurEarlierValue(int v) {
  const auto pristine = parse(makeFile(v));
  auto file = pristine;
  Overrides o;
  o.apps[220].sortas = "ZZZ ";
  applyOverrides(file, o);  // in effect; original: no sortas
  CHECK(o.apps.at(220).originalSortas.recorded && !o.apps.at(220).originalSortas.value);

  // Without `replaces`, the earlier value looks like Valve's.
  {
    auto f = file;
    auto copy = o;
    copy.apps[220].sortas = "ZZZ HL2";
    applyOverrides(f, copy);
    CHECK(copy.apps.at(220).originalSortas.value == "ZZZ ");
  }
  o.apps[220].sortas = "ZZZ HL2";
  o.apps[220].pending = true;
  o.apps[220].replacesSortas = "ZZZ ";

  // Restoring takes the earlier value as ours too.
  {
    auto f = file;
    CHECK(revertOverride(f, 220, o.apps.at(220)));
    CHECK(f.find(220)->data.findPath({"appinfo", "common", "sortas"}) == nullptr);
  }

  const auto r = applyOverrides(file, o);
  CHECK(resultFor(r, 220).status == ApplyStatus::Applied && !resultFor(r, 220).originalUpdated);
  const AppOverride& ov = o.apps.at(220);
  CHECK(ov.originalSortas.recorded && !ov.originalSortas.value);
  CHECK(!ov.pending && !ov.replacesSortas && r.overridesChanged);
  CHECK(file.find(220)->data.findPath({"appinfo", "common", "sortas"})->value == "ZZZ HL2");

  // A value that's neither ours nor the replaced one is still Valve's.
  auto valve = parse(makeFileWith(v, {{70, "Half-Life"}, {220, "Half-Life 2"}}));
  Overrides o2;
  o2.apps[220].name = "Mine";
  o2.apps[220].originalName = {.recorded = true, .value = "Old"};
  o2.apps[220].pending = true;
  o2.apps[220].replacesName = "Earlier";
  applyOverrides(valve, o2);
  CHECK(o2.apps.at(220).originalName.value == "Half-Life 2");
}

}  // namespace

int main() {
  for (int v : {27, 28, 29}) {
    testFirstApply(v);
    testSteamOverwrote(v);
    testValveRenamed(v);
    testMissingAndPartial(v);
    testHandWrittenAlreadyApplied(v);
    testFailedAppLeavesEverythingAlone(v);
    testRevert(v);
    testPending(v);
    testQueuedRestore(v);
    testReplacesOurEarlierValue(v);
  }
  return testResult();
}
