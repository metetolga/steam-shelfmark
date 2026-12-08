// SPDX-License-Identifier: GPL-3.0-or-later
import Foundation
import Testing

@testable import ShelfmarkKit

/// A generated appinfo.vdf (v29): apps 70 "Half-Life" and 220 "Half-Life 2"
/// (tests/make_fixture <out> 29).
let fixtureHex =
    "2944560701000000fa00000000000000460000006a0000000200000000f1536500000000" +
    "0000000019be811962dd26fc8c77d36f34205f89cb9b167640e20100f831c45f74d6cc13" +
    "3432ed56178494250540f04d00000000000001000000010200000048616c662d4c696665" +
    "00020300000092100000030400000000009040080808dc0000006c0000000200000000f1" +
    "53650000000000000000d8a023724f2ed978ae3b62f28dd69a5dc9e19ccf40e20100e8a0" +
    "48e86ab422ce3dc8e8d9931492614e5b7cda00000000000001000000010200000048616c" +
    "662d4c696665203200020300000092100000030400000000009040080808000000000500" +
    "0000617070696e666f00636f6d6d6f6e006e616d650067616d65696400726174696e6700"

/// Apps with types: 7 tool, 70 "game", 220 "Game", 380 "Demo"
/// (tests/make_fixture <out> 29 mixed).
let mixedFixtureHex =
    "2944560701000000140200000000000007000000770000000200000000f1536500000000" +
    "00000000224ecd3b3c60a4464679c10b5d71f0aef9f7654640e2010069734268c702de9c" +
    "ca6249f42a77661e22bf681e000000000000010000000102000000537465616d20436c69" +
    "656e74000203000000921000000304000000000090400105000000546f6f6c0008080846" +
    "000000740000000200000000f1536500000000000000001d26bef34127c3ff7c40b35a7d" +
    "ddbf8aa063f21140e20100d2ac599e6387dd66a035bc278a36dbc4e6201e900000000000" +
    "0001000000010200000048616c662d4c6966650002030000009210000003040000000000" +
    "9040010500000067616d6500080808dc000000760000000200000000f153650000000000" +
    "000000175f6b762cc31d8f7093adda2d87b0ee8301c35540e201008c6872af52f6736212" +
    "6ddccdbe02a39673fc2c9a00000000000001000000010200000048616c662d4c69666520" +
    "3200020300000092100000030400000000009040010500000047616d65000808087c0100" +
    "007f0000000200000000f1536500000000000000005eae241edd7ef9395fca09ec0101d7" +
    "cdfc137ca140e20100a38c49f654ba928102338ac74b7ffbd376a9b6a900000000000001" +
    "0000000102000000484c3220457069736f6465204f6e652044656d6f0002030000009210" +
    "0000030400000000009040010500000044656d6f00080808000000000600000061707069" +
    "6e666f00636f6d6d6f6e006e616d650067616d65696400726174696e67007479706500"

func fixtureDir(hex: String = fixtureHex) throws -> URL {
  let dir = FileManager.default.temporaryDirectory.appendingPathComponent("shelfmark-\(UUID().uuidString)")
  try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
  var bytes = [UInt8]()
  var index = hex.startIndex
  while index < hex.endIndex {
    let next = hex.index(index, offsetBy: 2)
    bytes.append(UInt8(hex[index..<next], radix: 16)!)
    index = next
  }
  try Data(bytes).write(to: dir.appendingPathComponent("appinfo.vdf"))
  return dir
}

@Test func listsGames() throws {
  let dir = try fixtureDir()
  defer { try? FileManager.default.removeItem(at: dir) }
  let library = try Library(appinfoPath: dir.appendingPathComponent("appinfo.vdf").path,
                            overridesPath: dir.appendingPathComponent("overrides.json").path)
  let games = library.games()
  #expect(games.map(\.id) == [70, 220])
  #expect(games.map(\.name) == ["Half-Life", "Half-Life 2"])
  #expect(games.allSatisfy { $0.sortAs == nil && !$0.hasSavedEdit })
}

@Test func renamesAndSaves() throws {
  let dir = try fixtureDir()
  defer { try? FileManager.default.removeItem(at: dir) }
  let appinfo = dir.appendingPathComponent("appinfo.vdf").path
  let overrides = dir.appendingPathComponent("overrides.json").path
  let library = try Library(appinfoPath: appinfo, overridesPath: overrides)
  try library.setName("HL2 (mine) ü", for: 220)
  #expect(library.games().first { $0.id == 220 }?.name == "HL2 (mine) ü")
  #expect(library.games().first { $0.id == 220 }?.hasSavedEdit == true)
  // A fresh session reads the same from disk.
  #expect(try Library(appinfoPath: appinfo, overridesPath: overrides).games().first { $0.id == 220 }?.name == "HL2 (mine) ü")
}

@Test func errorsBecomeSwiftErrors() throws {
  let dir = try fixtureDir()
  defer { try? FileManager.default.removeItem(at: dir) }
  #expect(throws: ShelfmarkError.self) { try Library(appinfoPath: dir.appendingPathComponent("nope.vdf").path) }
  let library = try Library(appinfoPath: dir.appendingPathComponent("appinfo.vdf").path,
                            overridesPath: dir.appendingPathComponent("overrides.json").path)
  #expect(throws: ShelfmarkError.self) { try library.setName("x", for: 4242) }
}

@Test func marksGames() throws {
  let dir = try fixtureDir(hex: mixedFixtureHex)
  defer { try? FileManager.default.removeItem(at: dir) }
  let library = try Library(appinfoPath: dir.appendingPathComponent("appinfo.vdf").path,
                            overridesPath: dir.appendingPathComponent("overrides.json").path)
  #expect(library.games().filter(\.isGame).map(\.id) == [70, 220, 380])
  #expect(library.games().first?.type == "Tool")
}

/// A fixture dir with paths, and a library over it.
struct Fixture {
  let dir: URL
  /// Laid out like Steam's folder: <dir>/appcache/appinfo.vdf, next to userdata/.
  let steamLayout: Bool
  var appinfo: String {
    (steamLayout ? dir.appendingPathComponent("appcache/appinfo.vdf") : dir.appendingPathComponent("appinfo.vdf")).path
  }
  var overrides: String { dir.appendingPathComponent("overrides.json").path }
  init(hex: String = fixtureHex, steamLayout: Bool = false) throws {
    dir = try fixtureDir(hex: hex)
    self.steamLayout = steamLayout
    if steamLayout {
      let appcache = dir.appendingPathComponent("appcache")
      try FileManager.default.createDirectory(at: appcache, withIntermediateDirectories: true)
      try FileManager.default.moveItem(at: dir.appendingPathComponent("appinfo.vdf"),
                                      to: appcache.appendingPathComponent("appinfo.vdf"))
    }
  }
  /// As Steam does when the user opens these games' pages in its library.
  func openInLibrary(_ ids: [UInt32]) throws {
    let cache = dir.appendingPathComponent("userdata/12345/config/librarycache")
    try FileManager.default.createDirectory(at: cache, withIntermediateDirectories: true)
    for id in ids { try Data("{}".utf8).write(to: cache.appendingPathComponent("\(id).json")) }
  }
  /// Backups of the fixture (written next to it, since it isn't Steam's own file).
  var backups: Int {
    let folder = URL(fileURLWithPath: appinfo).deletingLastPathComponent().path
    return ((try? FileManager.default.contentsOfDirectory(atPath: folder)) ?? [])
      .filter { $0.hasPrefix("appinfo.vdf.bak-") }.count
  }
  func library() throws -> Library { try Library(appinfoPath: appinfo, overridesPath: overrides) }
  func remove() { try? FileManager.default.removeItem(at: dir) }
  /// Put the original fixture back, as a Steam update would.
  func steamRewrites(hex: String = fixtureHex) throws {
    let other = try fixtureDir(hex: hex)
    defer { try? FileManager.default.removeItem(at: other) }
    try FileManager.default.removeItem(atPath: appinfo)
    try FileManager.default.copyItem(at: other.appendingPathComponent("appinfo.vdf"), to: URL(fileURLWithPath: appinfo))
  }
}

func game(_ library: Library, _ id: UInt32) -> Game? { library.games().first { $0.id == id } }

@Test func reportsPathsAndSteam() throws {
  let f = try Fixture()
  defer { f.remove() }
  let library = try f.library()
  #expect(library.appinfoPath == f.appinfo)
  #expect(library.overridesPath == f.overrides)
  // A copy is never Steam's file, so Steam "running" never applies to it.
  #expect(!library.isSteamsOwnFile)
  #expect(!library.steamRunning)
}

@Test func sortAsWithOriginals() throws {
  let f = try Fixture()
  defer { f.remove() }
  let library = try f.library()
  try library.setSortAs("ZZZ", for: 70)
  let g = try #require(game(library, 70))
  #expect(g.sortAs == "ZZZ")
  #expect(g.name == "Half-Life")
  let edit = try #require(g.edit)
  #expect(edit.state == .active)
  #expect(edit.sortAs == "ZZZ")
  #expect(edit.name == nil)
  #expect(edit.originalSortAs == .some(nil))  // recorded: there was none
  #expect(edit.originalName == nil)           // not recorded: never edited
  #expect(game(library, 220)?.edit == nil)
}

@Test func saveOnlyThenApply() throws {
  let f = try Fixture()
  defer { f.remove() }
  let library = try f.library()
  try library.setName("Mine", for: 220, mode: .saveOnly)
  #expect(game(library, 220)?.name == "Half-Life 2")  // appinfo.vdf untouched
  #expect(game(library, 220)?.edit?.state == .pending)
  #expect(game(library, 220)?.edit?.state.needsApply == true)
  let summary = try library.applyAll()
  #expect(summary.applied == 1)
  #expect(summary.failed == 0)
  #expect(summary.wroteAppinfo)
  #expect(game(library, 220)?.name == "Mine")
  #expect(game(library, 220)?.edit?.state == .active)
  #expect(game(library, 220)?.edit?.state.needsApply == false)
  #expect(try library.applyAll().alreadyApplied == 1)
}

@Test func restoresOriginals() throws {
  let f = try Fixture()
  defer { f.remove() }
  let library = try f.library()
  try library.setName("Mine", for: 70)
  try library.setSortAs("A", for: 70)
  try library.restore(70, name: false, sortAs: true)
  #expect(game(library, 70)?.sortAs == nil)
  #expect(game(library, 70)?.name == "Mine")
  try library.restore(70)
  #expect(game(library, 70)?.name == "Half-Life")
  #expect(game(library, 70)?.edit == nil)
}

@Test func queuedRestoreRunsOnApply() throws {
  let f = try Fixture()
  defer { f.remove() }
  let library = try f.library()
  try library.setName("Mine", for: 70)
  try library.restore(70, mode: .saveOnly)
  #expect(game(library, 70)?.name == "Mine")
  #expect(game(library, 70)?.edit?.restoreQueued == true)
  try library.applyAll()
  #expect(game(library, 70)?.name == "Half-Life")
  #expect(game(library, 70)?.edit == nil)
}

@Test func seesSteamOverwritingAndReapplies() throws {
  let f = try Fixture()
  defer { f.remove() }
  let library = try f.library()
  try library.setName("Mine", for: 70)
  try f.steamRewrites()
  try library.reload()
  #expect(game(library, 70)?.name == "Half-Life")
  #expect(game(library, 70)?.edit?.state == .overwritten)
  #expect(try library.applyAll().applied == 1)
  #expect(game(library, 70)?.name == "Mine")
}

@Test func mapsErrorCodes() throws {
  let f = try Fixture()
  defer { f.remove() }
  let library = try f.library()
  #expect(throws: ShelfmarkError.self) { try library.restore(70) }  // nothing saved
  do {
    try library.setSortAs("x", for: 4242)
    Issue.record("expected an error")
  } catch let error as ShelfmarkError {
    guard case .failed = error else { Issue.record("wrong case: \(error)"); return }
    #expect(error.message.contains("4242"))
  }
}

@Test func waitsForTheFileToSettle() throws {
  let f = try Fixture()
  defer { f.remove() }
  let start = Date()
  #expect(Library.waitForSteamToQuit(appinfoPath: f.appinfo, timeoutMs: 5000, quietMs: 200))
  #expect(Date().timeIntervalSince(start) >= 0.2)
  #expect(!Library.waitForSteamToQuit(appinfoPath: f.appinfo, timeoutMs: 100, quietMs: 1000))
}
