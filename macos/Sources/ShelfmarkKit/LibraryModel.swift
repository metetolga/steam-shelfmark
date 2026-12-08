// SPDX-License-Identifier: GPL-3.0-or-later
// The app's state and logic, kept out of the views so it can be tested:
// which games to show, how an edit is written (straight into appinfo.vdf, or
// saved as pending while Steam runs), and applying pending edits once Steam
// has quit.
import Foundation
import Observation
import os

/// `log stream --level info --predicate 'subsystem == "io.github.metetolga.steam-shelfmark"'`
/// shows what the app saw and did around Steam quitting.
private let log = Logger(subsystem: "io.github.metetolga.steam-shelfmark", category: "steam")

@MainActor @Observable
public final class LibraryModel {
  public enum Filter: String, CaseIterable, Identifiable, Sendable {
    /// The user's games: opened in Steam's library, or edited. Without
    /// library data (a copy of appinfo.vdf): every game and demo.
    case games = "Games"
    case edited = "Edited"
    public var id: Self { self }
  }

  /// A restore waiting for the user to confirm it (several apps at once).
  public struct RestoreRequest: Identifiable, Equatable, Sendable {
    public let id = UUID()
    public let appIds: [UInt32]
    public var title: String {
      appIds.count == 1 ? "Restore the original name and sort-as?"
                        : "Restore the originals of \(appIds.count) games?"
    }
  }

  public enum Notice: Equatable, Sendable {
    case info(String)
    case error(String)
  }

  public private(set) var games: [Game] = []
  /// Set when appinfo.vdf couldn't be opened; `games` is empty then.
  public private(set) var loadError: String?
  public private(set) var steamRunning = false
  /// Waiting for Steam to finish quitting, then applying.
  public private(set) var applyingAfterQuit = false
  public var notice: Notice?
  /// Shown as a confirmation dialog; `confirmRestore()` carries it out.
  public var restoreRequest: RestoreRequest?
  /// appinfo.vdf is Steam's own and Steam's library data was found.
  public private(set) var knowsLibrary = false
  public var filter: Filter = .games
  public var search = ""

  private var library: Library?
  /// Waiting edits were applied (or tried) since Steam last ran. Cleared when
  /// Steam runs again, so a failed apply isn't retried every few seconds.
  private var appliedSinceSteamRan = false
  /// Keeps macOS from napping the app while edits wait for Steam to quit,
  /// so the quit is noticed (and applied) before Steam might start again.
  private var keepAwake: (any NSObjectProtocol)?
  private let appinfoPath: String
  private let overridesPath: String
  private let quietMs: Int32
  private let steamCheck: (@MainActor () -> Bool)?

  /// Empty paths mean Steam's appinfo.vdf and our default saved-edits file.
  /// `steamCheck` replaces asking the system whether Steam runs (for tests).
  public init(appinfoPath: String = "", overridesPath: String = "", quietMs: Int32 = 1000,
              steamCheck: (@MainActor () -> Bool)? = nil) {
    self.appinfoPath = appinfoPath
    self.overridesPath = overridesPath
    self.quietMs = quietMs
    self.steamCheck = steamCheck
  }

  // MARK: What the window shows

  public var visibleGames: [Game] {
    let needle = search.trimmingCharacters(in: .whitespaces)
    return games.filter { game in
      switch filter {
      case .games:
        let mine = knowsLibrary ? game.openedInLibrary : game.isGame
        guard mine || game.hasSavedEdit else { return false }
      case .edited:
        guard game.hasSavedEdit else { return false }
      }
      return needle.isEmpty || LibraryModel.matches(game, needle)
    }
  }

  public var editedCount: Int { games.filter(\.hasSavedEdit).count }
  /// Saved edits that aren't in Steam's library yet (pending, or replaced by Steam).
  public var waitingCount: Int { games.filter { $0.edit?.needsApply == true }.count }

  // MARK: Loading

  /// Open appinfo.vdf; if Steam isn't running, apply any edits waiting for it
  /// (Steam may have quit while the app wasn't open).
  public func load() {
    do {
      library = try Library(appinfoPath: appinfoPath, overridesPath: overridesPath)
      loadError = nil
    } catch {
      library = nil
      games = []
      loadError = LibraryModel.describe(error)
      return
    }
    updateSteam()
    refreshGames()
    if !steamRunning {
      if waitingCount > 0 { applyWaiting() }
      appliedSinceSteamRan = true
    }
    updateKeepAwake()
  }

  /// Re-read appinfo.vdf if it changed (Steam updated a game, the CLI wrote it).
  public func refresh() {
    guard library != nil else { return load() }
    updateSteam()
    do {
      try library?.reload()
    } catch {
      notice = .error(LibraryModel.describe(error))
    }
    refreshGames()
  }

  // MARK: Editing

  /// Rename. An empty name is ignored; the recorded original drops the edit.
  public func setName(_ newName: String, for game: Game) {
    guard !newName.isEmpty, newName != game.effectiveName else { return }
    if game.edit?.name != nil, case .some(.some(let original)) = game.edit?.originalName, newName == original {
      return restore(game, name: true, sortAs: false)
    }
    write { library, mode in try library.setName(newName, for: game.id, mode: mode) }
  }

  /// Set the sort-as. Empty (or the recorded original) drops our sort-as edit.
  public func setSortAs(_ newValue: String, for game: Game) {
    guard newValue != (game.effectiveSortAs ?? "") else { return }
    let original: String?? = game.edit?.originalSortAs
    if game.edit?.sortAs != nil, newValue.isEmpty || original.map({ $0 == newValue }) == true {
      return restore(game, name: false, sortAs: true)
    }
    guard !newValue.isEmpty else { return }
    write { library, mode in try library.setSortAs(newValue, for: game.id, mode: mode) }
  }

  /// Drop the saved edit and put Steam's originals back.
  public func restoreOriginal(_ game: Game) {
    restore(appIds: [game.id])
  }

  /// Of these apps, the ones a restore would change: edited, with at least one
  /// field not already queued to be restored.
  public func restorable(_ ids: Set<UInt32>) -> [UInt32] {
    games.filter { ids.contains($0.id) && $0.edit?.hasRestorableField == true }.map(\.id)
  }

  /// Restore the selected apps: one at once, several after confirming.
  public func requestRestore(_ ids: Set<UInt32>) {
    let targets = restorable(ids)
    if targets.count == 1 {
      restore(appIds: targets)
    } else if !targets.isEmpty {
      restoreRequest = RestoreRequest(appIds: targets)
    }
  }

  /// Restore every edited app, after confirming.
  public func requestRestoreAll() {
    let targets = restorable(Set(games.map(\.id)))
    if !targets.isEmpty { restoreRequest = RestoreRequest(appIds: targets) }
  }

  public func confirmRestore() {
    guard let request = restoreRequest else { return }
    restoreRequest = nil
    restore(appIds: request.appIds)
  }

  /// Apply waiting edits now. Steam must not be running.
  public func applyNow() {
    updateSteam()
    if steamRunning {
      notice = .error("Quit Steam first: it rewrites its library file when it quits. "
                      + "Edits saved now go in automatically once Steam has quit.")
      return
    }
    applyWaiting(reportNothing: true)
  }

  // MARK: Steam launching and quitting

  /// Look at whether Steam runs now; if it isn't running and edits are
  /// waiting, apply them (once per time Steam was down). Deliberately not
  /// "if it has just quit": something else (a refresh when the window comes to
  /// the front, which happens as Steam's window closes) may have noticed the
  /// quit first. The app calls this whenever any app launches or quits, on
  /// activation, and on a timer.
  public func checkSteam() async {
    let wasRunning = steamRunning
    updateSteam()
    guard !steamRunning else { return }
    if wasRunning || (waitingCount > 0 && !appliedSinceSteamRan) {
      log.info("Steam not running (was running: \(wasRunning)), \(self.waitingCount) edits waiting: applying")
      await steamDidQuit()
    }
  }

  /// Steam quit: wait until it has finished writing appinfo.vdf, then apply
  /// what's waiting (including edits a Steam update replaced).
  public func steamDidQuit() async {
    guard library != nil, !applyingAfterQuit else { return }
    applyingAfterQuit = true
    updateKeepAwake()
    defer {
      applyingAfterQuit = false
      updateKeepAwake()
    }
    let path = library?.appinfoPath ?? appinfoPath
    let quietMs = quietMs
    let settled = await Task.detached {
      Library.waitForSteamToQuit(appinfoPath: path, timeoutMs: 120_000, quietMs: quietMs)
    }.value
    refresh()
    guard settled, !steamRunning else {
      log.info("Steam quit, but appinfo.vdf didn't settle or Steam is back (settled: \(settled)); not applying")
      return
    }
    if waitingCount > 0 { applyWaiting() }
    appliedSinceSteamRan = true
  }

  // MARK: Internals

  private func restore(_ game: Game, name: Bool, sortAs: Bool) {
    write { library, mode in try library.restore(game.id, name: name, sortAs: sortAs, mode: mode) }
  }

  /// All fields of these apps, in one write (one backup).
  private func restore(appIds: [UInt32]) {
    guard !appIds.isEmpty else { return }
    write { library, mode in try library.restore(appIds, mode: mode) }
  }

  /// Write straight into appinfo.vdf, or save as pending while Steam runs.
  private func write(_ operation: (Library, WriteMode) throws -> Void) {
    guard let library else { return }
    updateSteam()
    var mode: WriteMode = steamRunning ? .saveOnly : .apply
    do {
      do {
        try operation(library, mode)
      } catch ShelfmarkError.steamRunning {
        // Steam started since we last looked.
        steamRunning = true
        mode = .saveOnly
        try operation(library, mode)
      }
      notice = mode == .saveOnly ? .info("Saved. Steam is running, so this goes into your library when Steam quits.") : nil
    } catch {
      notice = .error(LibraryModel.describe(error))
    }
    refreshGames()
  }

  private func applyWaiting(reportNothing: Bool = false) {
    guard let library else { return }
    do {
      let summary = try library.applyAll()
      log.info("apply: \(summary.applied) applied, \(summary.alreadyApplied) already in, \(summary.failed) failed")
      if !summary.failures.isEmpty {
        notice = .error("Couldn't apply: " + summary.failures.joined(separator: "; "))
      } else if summary.applied > 0 {
        notice = .info(summary.applied == 1 ? "Applied 1 edit to Steam's library."
                                            : "Applied \(summary.applied) edits to Steam's library.")
      } else if reportNothing {
        notice = .info("Nothing to apply: Steam's library already has every edit.")
      }
    } catch ShelfmarkError.steamRunning(let message) {
      log.info("apply refused: Steam is running")
      steamRunning = true
      notice = .error(message)
    } catch {
      log.error("apply failed: \(LibraryModel.describe(error))")
      notice = .error(LibraryModel.describe(error))
    }
    refreshGames()
  }

  private func updateSteam() {
    let now = steamCheck?() ?? library?.steamRunning ?? false
    if now != steamRunning { log.info("Steam \(now ? "started" : "quit")") }
    if now { appliedSinceSteamRan = false }
    steamRunning = now
    updateKeepAwake()
  }

  /// For tests: is the app holding off App Nap?
  var isKeepingAwake: Bool { keepAwake != nil }

  private func updateKeepAwake() {
    let needed = applyingAfterQuit || (steamRunning && waitingCount > 0)
    if needed, keepAwake == nil {
      keepAwake = ProcessInfo.processInfo.beginActivity(
        options: .userInitiatedAllowingIdleSystemSleep, reason: "Edits wait for Steam to quit")
    } else if !needed, let activity = keepAwake {
      ProcessInfo.processInfo.endActivity(activity)
      keepAwake = nil
    }
  }

  private func refreshGames() {
    games = library?.games() ?? []
    knowsLibrary = library?.knowsLibrary ?? false
    updateKeepAwake()
  }

  private static func matches(_ game: Game, _ needle: String) -> Bool {
    if String(game.id) == needle { return true }
    var texts = [game.name, game.effectiveName]
    if let s = game.effectiveSortAs { texts.append(s) }
    if case .some(.some(let original)) = game.edit?.originalName { texts.append(original) }
    return texts.contains { $0.localizedCaseInsensitiveContains(needle) }
  }

  private static func describe(_ error: Error) -> String {
    (error as? ShelfmarkError)?.message ?? error.localizedDescription
  }
}
