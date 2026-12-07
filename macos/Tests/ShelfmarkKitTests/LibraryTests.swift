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

func fixtureDir() throws -> URL {
  let dir = FileManager.default.temporaryDirectory.appendingPathComponent("shelfmark-\(UUID().uuidString)")
  try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
  var bytes = [UInt8]()
  var index = fixtureHex.startIndex
  while index < fixtureHex.endIndex {
    let next = fixtureHex.index(index, offsetBy: 2)
    bytes.append(UInt8(fixtureHex[index..<next], radix: 16)!)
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
  var library = try Library(appinfoPath: appinfo, overridesPath: overrides)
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
  var library = try Library(appinfoPath: dir.appendingPathComponent("appinfo.vdf").path,
                            overridesPath: dir.appendingPathComponent("overrides.json").path)
  #expect(throws: ShelfmarkError.self) { try library.setName("x", for: 4242) }
}
