// SPDX-License-Identifier: GPL-3.0-or-later
import Foundation
import Testing

@testable import ShelfmarkKit

/// Plays Steam for the model: the fixtures are never Steam's own file, so
/// the real check would always say "not running".
@MainActor final class FakeSteam {
  var running = false
}

@MainActor func makeModel(_ f: Fixture, steam: FakeSteam) -> LibraryModel {
  LibraryModel(appinfoPath: f.appinfo, overridesPath: f.overrides, quietMs: 100, steamCheck: { steam.running })
}

@MainActor func shown(_ model: LibraryModel, _ id: UInt32) -> Game? { model.games.first { $0.id == id } }

@MainActor @Test func filtersAndSearches() throws {
  let f = try Fixture(hex: mixedFixtureHex)
  defer { f.remove() }
  let model = makeModel(f, steam: FakeSteam())
  model.load()
  #expect(model.loadError == nil)
  #expect(!model.knowsLibrary)  // a copy: no Steam library data, so games and demos
  #expect(model.visibleGames.map(\.id) == [70, 220, 380])  // the tool (7) is hidden
  model.filter = .edited
  #expect(model.visibleGames.isEmpty)
  model.setSortAs("Zed", for: try #require(shown(model, 220)))
  #expect(model.visibleGames.map(\.id) == [220])
  model.filter = .games
  model.search = "half"
  #expect(model.visibleGames.map(\.id) == [70, 220])
  model.search = "zed"
  #expect(model.visibleGames.map(\.id) == [220])
  model.search = "380"
  #expect(model.visibleGames.map(\.id) == [380])
}

@MainActor @Test func editsGoStraightInWhenSteamIsQuit() throws {
  let f = try Fixture()
  defer { f.remove() }
  let model = makeModel(f, steam: FakeSteam())
  model.load()
  model.setName("Mine", for: try #require(shown(model, 70)))
  #expect(shown(model, 70)?.name == "Mine")  // in appinfo.vdf
  #expect(shown(model, 70)?.edit?.state == .active)
  #expect(model.notice == nil)
  #expect(try f.library().games().first?.name == "Mine")
}

@MainActor @Test func whileSteamRunsEditsWaitForItToQuit() async throws {
  let f = try Fixture()
  defer { f.remove() }
  let steam = FakeSteam()
  steam.running = true
  let model = makeModel(f, steam: steam)
  model.load()
  #expect(model.steamRunning)
  model.setName("Mine", for: try #require(shown(model, 70)))
  model.setSortAs("Zed", for: try #require(shown(model, 220)))
  #expect(shown(model, 70)?.name == "Half-Life")  // appinfo.vdf untouched
  #expect(shown(model, 70)?.effectiveName == "Mine")  // what the table shows
  #expect(shown(model, 220)?.effectiveSortAs == "Zed")
  #expect(model.waitingCount == 2)
  guard case .info = model.notice else { Issue.record("expected a saved notice"); return }

  model.applyNow()  // refused while Steam runs
  guard case .error = model.notice else { Issue.record("expected an error notice"); return }
  #expect(shown(model, 70)?.name == "Half-Life")

  steam.running = false
  await model.steamDidQuit()
  #expect(!model.applyingAfterQuit)
  #expect(shown(model, 70)?.name == "Mine")
  #expect(shown(model, 220)?.sortAs == "Zed")
  #expect(model.waitingCount == 0)
  #expect(model.notice == .info("Applied 2 edits to Steam's library."))
}

@MainActor @Test func appliesWaitingEditsAtLaunch() throws {
  let f = try Fixture()
  defer { f.remove() }
  let library = try f.library()
  try library.setName("Mine", for: 70, mode: .saveOnly)

  let steam = FakeSteam()
  steam.running = true
  let whileRunning = makeModel(f, steam: steam)
  whileRunning.load()
  #expect(shown(whileRunning, 70)?.name == "Half-Life")  // not while Steam runs
  #expect(whileRunning.waitingCount == 1)

  steam.running = false
  let model = makeModel(f, steam: steam)
  model.load()
  #expect(shown(model, 70)?.name == "Mine")
  #expect(model.waitingCount == 0)
}

@MainActor @Test func steamQuittingReappliesWhatItReplaced() async throws {
  let f = try Fixture()
  defer { f.remove() }
  let model = makeModel(f, steam: FakeSteam())
  model.load()
  model.setName("Mine", for: try #require(shown(model, 70)))
  try f.steamRewrites()  // a Steam update put the old name back
  await model.steamDidQuit()
  #expect(shown(model, 70)?.name == "Mine")
}

@MainActor @Test func emptyAndOriginalValuesDropTheEdit() throws {
  let f = try Fixture()
  defer { f.remove() }
  let model = makeModel(f, steam: FakeSteam())
  model.load()
  model.setName("", for: try #require(shown(model, 70)))
  #expect(shown(model, 70)?.edit == nil)  // an empty name is ignored

  model.setSortAs("Zed", for: try #require(shown(model, 70)))
  model.setName("Mine", for: try #require(shown(model, 70)))
  model.setSortAs("", for: try #require(shown(model, 70)))
  #expect(shown(model, 70)?.sortAs == nil)
  #expect(shown(model, 70)?.edit?.sortAs == nil)
  model.setName("Half-Life", for: try #require(shown(model, 70)))  // the original
  #expect(shown(model, 70)?.edit == nil)
  #expect(shown(model, 70)?.name == "Half-Life")
}

@MainActor @Test func restoreWhileSteamRunsIsQueued() async throws {
  let f = try Fixture()
  defer { f.remove() }
  let steam = FakeSteam()
  let model = makeModel(f, steam: steam)
  model.load()
  model.setName("Mine", for: try #require(shown(model, 70)))
  steam.running = true
  model.restoreOriginal(try #require(shown(model, 70)))
  #expect(shown(model, 70)?.name == "Mine")
  #expect(shown(model, 70)?.effectiveName == "Half-Life")
  #expect(model.waitingCount == 1)
  steam.running = false
  await model.steamDidQuit()
  #expect(shown(model, 70)?.name == "Half-Life")
  #expect(shown(model, 70)?.edit == nil)
}

@MainActor @Test func reportsAMissingFile() throws {
  let f = try Fixture()
  defer { f.remove() }
  let model = LibraryModel(appinfoPath: f.appinfo + ".missing", overridesPath: f.overrides)
  model.load()
  #expect(model.loadError?.contains("no such file") == true)
  #expect(model.games.isEmpty)
}

@MainActor @Test func checkSteamAppliesOnlyWhenSteamHasJustQuit() async throws {
  let f = try Fixture()
  defer { f.remove() }
  let steam = FakeSteam()
  steam.running = true
  let model = makeModel(f, steam: steam)
  model.load()
  model.setName("Mine", for: try #require(shown(model, 70)))
  await model.checkSteam()  // still running: nothing happens
  #expect(shown(model, 70)?.name == "Half-Life")
  steam.running = false
  await model.checkSteam()
  #expect(!model.steamRunning)
  #expect(shown(model, 70)?.name == "Mine")
}

/// Changing a sort-as twice must keep Steam's original (none), not our first
/// value: from the app's manual test ("ZZZ " then "ZZZ Baldur's Gate 3").
@MainActor @Test func editingAnEditKeepsTheOriginal() async throws {
  let f = try Fixture()
  defer { f.remove() }
  let steam = FakeSteam()
  let model = makeModel(f, steam: steam)
  model.load()
  model.setSortAs("ZZZ ", for: try #require(shown(model, 70)))
  model.setSortAs("ZZZ Half-Life", for: try #require(shown(model, 70)))
  #expect(shown(model, 70)?.edit?.originalSortAs == .some(nil))

  steam.running = true  // the second change waits for Steam to quit
  model.setSortAs("ZZZ HL", for: try #require(shown(model, 70)))
  steam.running = false
  await model.steamDidQuit()
  #expect(shown(model, 70)?.sortAs == "ZZZ HL")
  #expect(shown(model, 70)?.edit?.originalSortAs == .some(nil))
  model.restoreOriginal(try #require(shown(model, 70)))
  #expect(shown(model, 70)?.sortAs == nil)
  #expect(shown(model, 70)?.edit == nil)
}

@MainActor @Test func gamesAreTheOnesInSteamsLibrary() throws {
  let f = try Fixture(hex: mixedFixtureHex, steamLayout: true)
  defer { f.remove() }
  let model = makeModel(f, steam: FakeSteam())
  model.load()
  #expect(!model.knowsLibrary)  // Steam's layout, but nothing opened yet: games and demos
  #expect(model.visibleGames.map(\.id) == [70, 220, 380])

  try f.openInLibrary([220, 7])  // a tool can be in the library too
  model.refresh()
  #expect(model.knowsLibrary)
  #expect(model.visibleGames.map(\.id) == [7, 220])
  #expect(shown(model, 220)?.openedInLibrary == true)
  #expect(shown(model, 70)?.openedInLibrary == false)

  // An edited app always shows, in the library or not.
  model.setName("Mine", for: try #require(shown(model, 70)))
  #expect(model.visibleGames.map(\.id) == [7, 70, 220])
  model.search = "mine"
  #expect(model.visibleGames.map(\.id) == [70])
}

@MainActor @Test func restoringSeveralAsksFirstAndWritesOnce() throws {
  let f = try Fixture(hex: mixedFixtureHex)
  defer { f.remove() }
  let model = makeModel(f, steam: FakeSteam())
  model.load()
  for id: UInt32 in [70, 220, 380] { model.setName("Mine \(id)", for: try #require(shown(model, id))) }
  #expect(model.editedCount == 3)
  #expect(model.restorable([7, 70]) == [70])  // 7 has no edit

  // One: straight away.
  model.requestRestore([70, 7])
  #expect(model.restoreRequest == nil)
  #expect(shown(model, 70)?.name == "Half-Life")

  // Several: asks; cancelling changes nothing.
  model.requestRestore([220, 380])
  #expect(model.restoreRequest?.appIds == [220, 380])
  #expect(model.restoreRequest?.title == "Restore the originals of 2 games?")
  model.restoreRequest = nil
  #expect(model.editedCount == 2)

  // Restore all: one write, so one backup, for both.
  let backups = f.backups
  model.requestRestoreAll()
  #expect(model.restoreRequest?.appIds == [220, 380])
  model.confirmRestore()
  #expect(model.restoreRequest == nil)
  #expect(model.editedCount == 0)
  #expect(shown(model, 220)?.name == "Half-Life 2")
  #expect(f.backups == backups + 1)
  model.requestRestoreAll()
  #expect(model.restoreRequest == nil)  // nothing left to restore
}

@MainActor @Test func restoringSeveralWhileSteamRunsIsQueued() async throws {
  let f = try Fixture(hex: mixedFixtureHex)
  defer { f.remove() }
  let steam = FakeSteam()
  let model = makeModel(f, steam: steam)
  model.load()
  model.setName("A", for: try #require(shown(model, 70)))
  model.setSortAs("B", for: try #require(shown(model, 220)))
  steam.running = true
  model.requestRestore([70, 220])
  model.confirmRestore()
  #expect(shown(model, 70)?.name == "A")  // not yet
  #expect(shown(model, 70)?.effectiveName == "Half-Life")
  #expect(model.restorable([70, 220]).isEmpty)  // already queued
  steam.running = false
  await model.steamDidQuit()
  #expect(shown(model, 70)?.name == "Half-Life")
  #expect(shown(model, 220)?.sortAs == nil)
  #expect(model.editedCount == 0)
}

/// Found with the downloaded app: quitting Steam brings Shelfmark's window to
/// the front, and the activation's refresh() saw "Steam not running" first,
/// so the quit check found no change and never applied.
@MainActor @Test func steamQuittingIsSeenEvenIfARefreshNoticedItFirst() async throws {
  let f = try Fixture()
  defer { f.remove() }
  let steam = FakeSteam()
  steam.running = true
  let model = makeModel(f, steam: steam)
  model.load()
  model.setSortAs("ZZZ", for: try #require(shown(model, 70)))
  #expect(model.waitingCount == 1)
  steam.running = false
  model.refresh()  // the window coming to the front
  await model.checkSteam()
  #expect(shown(model, 70)?.sortAs == "ZZZ")
  #expect(model.waitingCount == 0)
}

/// Applying while Steam is down happens once; it's tried again only after
/// Steam has run (so a failing apply isn't retried every few seconds).
@MainActor @Test func applyingWhileSteamIsDownHappensOncePerQuit() async throws {
  let f = try Fixture()
  defer { f.remove() }
  let steam = FakeSteam()
  let model = makeModel(f, steam: steam)
  model.load()  // Steam not running: applied (nothing waiting) at launch
  try f.library().setName("Saved elsewhere", for: 70, mode: .saveOnly)  // e.g. the CLI with --save-only
  model.refresh()
  await model.checkSteam()
  #expect(shown(model, 70)?.edit?.state == .pending)  // not retried while Steam stays down
  steam.running = true
  await model.checkSteam()
  steam.running = false
  await model.checkSteam()
  #expect(shown(model, 70)?.name == "Saved elsewhere")
}

/// The app holds off App Nap only while edits wait for Steam to quit.
@MainActor @Test func staysAwakeOnlyWhileEditsWait() async throws {
  let f = try Fixture()
  defer { f.remove() }
  let steam = FakeSteam()
  steam.running = true
  let model = makeModel(f, steam: steam)
  model.load()
  #expect(!model.isKeepingAwake)  // nothing waiting
  model.setSortAs("ZZZ", for: try #require(shown(model, 70)))
  #expect(model.isKeepingAwake)
  steam.running = false
  await model.checkSteam()
  #expect(model.waitingCount == 0)
  #expect(!model.isKeepingAwake)
}

/// The same with the app opened before Steam: Steam starting must re-arm
/// applying, even when the window's refresh notices the quit first.
@MainActor @Test func appOpenedBeforeSteamStillAppliesAfterItQuits() async throws {
  let f = try Fixture()
  defer { f.remove() }
  let steam = FakeSteam()
  let model = makeModel(f, steam: steam)
  model.load()  // Steam not running yet
  steam.running = true
  await model.checkSteam()  // Steam started
  model.setSortAs("ZZZ", for: try #require(shown(model, 70)))
  #expect(model.waitingCount == 1)
  steam.running = false
  model.refresh()  // the window coming to the front as Steam's closes
  await model.checkSteam()
  #expect(shown(model, 70)?.sortAs == "ZZZ")
}

/// Found by the user (Deadlock): with the name's restore queued and a new
/// sort-as waiting, the sort-as must still be restorable.
@MainActor @Test func aQueuedRestoreOfOneFieldLeavesTheOtherRestorable() async throws {
  let f = try Fixture()
  defer { f.remove() }
  let steam = FakeSteam()
  let model = makeModel(f, steam: steam)
  model.load()
  model.setName("Mine", for: try #require(shown(model, 70)))  // written
  steam.running = true
  model.restoreOriginal(try #require(shown(model, 70)))      // name restore queued
  #expect(model.restorable([70]).isEmpty)                    // nothing else to restore yet
  model.setSortAs("ZZZ", for: try #require(shown(model, 70))) // waiting
  #expect(shown(model, 70)?.edit?.restoreName == true)
  #expect(model.restorable([70]) == [70])
  model.requestRestore([70])
  #expect(shown(model, 70)?.effectiveSortAs == nil)          // the waiting sort-as is dropped
  #expect(shown(model, 70)?.effectiveName == "Half-Life")
  #expect(model.restorable([70]).isEmpty)
  steam.running = false
  await model.checkSteam()
  #expect(shown(model, 70)?.name == "Half-Life")
  #expect(shown(model, 70)?.edit == nil)
}
