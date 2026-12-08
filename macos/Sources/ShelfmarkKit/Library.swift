// SPDX-License-Identifier: GPL-3.0-or-later
// Swift side of the library: wraps shelfmark::Session (C++) in Swift types.
import CxxStdlib
import ShelfmarkCxx

/// A saved edit compared with appinfo.vdf.
public enum EditState: Equatable, Sendable {
  /// Saved while Steam was running; goes into appinfo.vdf once Steam has quit.
  case pending
  /// appinfo.vdf has every saved value.
  case active
  /// Steam replaced at least one saved value (an update); applying puts it back.
  case overwritten
  /// The app is no longer in appinfo.vdf.
  case missingApp
  /// The edit can't be applied.
  case error(String)

  /// Applying would change appinfo.vdf.
  public var needsApply: Bool { self == .pending || self == .overwritten }
}

public struct Game: Identifiable, Equatable, Sendable {
  public let id: UInt32
  public let name: String
  public let sortAs: String?
  public let type: String
  /// A game or demo; everything else in appinfo.vdf (tools, configs, DLC) is not.
  public let isGame: Bool
  /// The user has opened this app's page in Steam's library (see Library.knowsLibrary).
  public let openedInLibrary: Bool
  public var hasSavedEdit: Bool { edit != nil }
  /// nil: no saved edit for this app.
  public let edit: SavedEdit?

  public init(id: UInt32, name: String, sortAs: String?, type: String, isGame: Bool,
              openedInLibrary: Bool = false, edit: SavedEdit?) {
    self.id = id
    self.name = name
    self.sortAs = sortAs
    self.type = type
    self.isGame = isGame
    self.openedInLibrary = openedInLibrary
    self.edit = edit
  }
}

public struct SavedEdit: Equatable, Sendable {
  public let state: EditState
  /// The saved values (nil: that field isn't edited).
  public let name: String?
  public let sortAs: String?
  /// What Steam had before our first edit; nil: not recorded. `.some(nil)`: the
  /// field was absent (sort-as usually is).
  public let originalName: String??
  public let originalSortAs: String??
  /// Removing is queued for the next apply (Steam was running): put the
  /// original of these fields back.
  public let restoreName: Bool
  public let restoreSortAs: Bool
  public var restoreQueued: Bool { restoreName || restoreSortAs }
  /// A field with a saved value that isn't already queued to be restored:
  /// restoring would still change something.
  public var hasRestorableField: Bool { (name != nil && !restoreName) || (sortAs != nil && !restoreSortAs) }
  /// Applying would change appinfo.vdf.
  public var needsApply: Bool { state.needsApply || restoreQueued }
}

extension Game {
  /// The name Steam shows once the saved edits are applied (now, if they are).
  public var effectiveName: String {
    guard let edit else { return name }
    if edit.restoreName {
      if case .some(.some(let original)) = edit.originalName { return original }
      return name
    }
    return edit.name ?? name
  }

  /// The sort-as Steam uses once the saved edits are applied (nil: none).
  public var effectiveSortAs: String? {
    guard let edit else { return sortAs }
    if edit.restoreSortAs {
      if case .some(let original) = edit.originalSortAs { return original }
      return sortAs
    }
    return edit.sortAs ?? sortAs
  }

  /// What Steam's library sorts by: the sort-as if there is one, else the name.
  public var sortKey: String { effectiveSortAs ?? effectiveName }
}

public enum WriteMode: Sendable {
  /// Write the saved edits and appinfo.vdf. Refused while Steam is running.
  case apply
  /// Save the edit as pending; allowed while Steam runs. `applyAll` writes it later.
  case saveOnly

  var cxx: shelfmark.WriteMode { self == .apply ? .Apply : .SaveOnly }
}

public enum ShelfmarkError: Error, Equatable, Sendable {
  case steamRunning(String)
  case busy(String)
  case failed(code: Int, message: String)

  public var message: String {
    switch self {
    case .steamRunning(let m), .busy(let m), .failed(_, let m): m
    }
  }
}

/// What `applyAll` did.
public struct ApplySummary: Equatable, Sendable {
  public let applied: Int
  public let alreadyApplied: Int
  public let missing: Int
  public let failed: Int
  /// "app id: reason" for each failed app.
  public let failures: [String]
  public let wroteAppinfo: Bool
}

/// A class, not a struct: the session holds the whole parsed file, which a
/// struct would copy on every write.
public final class Library {
  private var session: shelfmark.Session

  /// Opens Steam's appinfo.vdf (or `appinfoPath`) and the saved edits (or `overridesPath`).
  /// Reading is fine while Steam runs.
  public init(appinfoPath: String = "", overridesPath: String = "") throws {
    session = shelfmark.Session.openAt(std.string(appinfoPath), std.string(overridesPath))
    try Library.check(session.status())
  }

  public var appinfoPath: String { String(session.appinfoPath()) }
  public var overridesPath: String { String(session.overridesPath()) }

  /// Is this Steam's own appinfo.vdf (not a copy)?
  public var isSteamsOwnFile: Bool { session.isSteamsOwnFile() }
  /// Is Steam running? Only ever true for Steam's own file.
  public var steamRunning: Bool { session.steamRunning() }

  /// Every app in appinfo.vdf, in file order, with its saved edit if any.
  public func games() -> [Game] {
    var edits: [UInt32: SavedEdit] = [:]
    // One listing for both the edits and the rows (it reads the saved edits
    // and does a dry-run apply).
    let listing = session.listOverrides()
    for row in listing.rows {
      let saved = row.saved
      edits[row.appId] = SavedEdit(
        state: Library.state(row.state, error: String(row.error)),
        name: Optional(fromCxx: saved.name).map(String.init),
        sortAs: Optional(fromCxx: saved.sortas).map(String.init),
        originalName: Library.original(saved.originalName),
        originalSortAs: Library.original(saved.originalSortas),
        restoreName: saved.restoreName, restoreSortAs: saved.restoreSortas)
    }
    return session.games(listing).map { row in
      Game(id: row.appId, name: String(row.name), sortAs: Optional(fromCxx: row.sortas).map(String.init),
           type: String(row.type), isGame: row.isGame, openedInLibrary: row.openedInLibrary,
           edit: edits[row.appId])
    }
  }

  /// Does Steam's folder say which apps are in the user's library (pages
  /// opened there)? False for a copy of appinfo.vdf, or a Steam without that data.
  public var knowsLibrary: Bool { session.knowsLibrary() }

  /// Re-read appinfo.vdf if it changed on disk (Steam quit or updated it).
  public func reload() throws {
    try Library.check(session.reload())
  }

  public func setName(_ name: String, for appId: UInt32, mode: WriteMode = .apply) throws {
    try Library.check(session.setField(appId, .Name, std.string(name), mode.cxx).status)
  }

  public func setSortAs(_ sortAs: String, for appId: UInt32, mode: WriteMode = .apply) throws {
    try Library.check(session.setField(appId, .SortAs, std.string(sortAs), mode.cxx).status)
  }

  /// Drop the saved edit of these fields and put Steam's originals back where
  /// appinfo.vdf still has our value. With `.saveOnly`, restoring is queued
  /// for the next apply.
  public func restore(_ appId: UInt32, name: Bool = true, sortAs: Bool = true,
                               mode: WriteMode = .apply) throws {
    var fields = shelfmark.RevertFields()
    fields.name = name
    fields.sortas = sortAs
    try Library.check(session.remove(appId, fields, mode.cxx).status)
  }

  /// `restore` for several apps (all fields) in one write and one backup. All or
  /// nothing: an app without a saved edit fails the call.
  public func restore(_ appIds: [UInt32], mode: WriteMode = .apply) throws {
    var list = shelfmark.AppIdList()
    for id in appIds { list.push_back(id) }
    try Library.check(session.removeMany(list, mode.cxx).status)
  }

  /// Write every saved edit (and queued restore) into appinfo.vdf.
  @discardableResult
  public func applyAll() throws -> ApplySummary {
    let r = session.applyAll(.Apply)
    try Library.check(r.status)
    let failures = r.apps.filter { $0.status == .Failed }.map { "\($0.appId): \(String($0.error))" }
    return ApplySummary(applied: Int(r.applied), alreadyApplied: Int(r.alreadyApplied), missing: Int(r.missing),
                        failed: Int(r.failed), failures: failures, wroteAppinfo: r.write.wroteAppinfo)
  }

  /// Blocks until Steam has quit and appinfo.vdf has stopped changing for
  /// `quietMs` (Steam writes it as it quits). false: `timeoutMs` passed first
  /// (negative: no limit). Opens its own session, so it can run on any thread.
  public static func waitForSteamToQuit(appinfoPath: String, timeoutMs: Int32, quietMs: Int32 = 1000) -> Bool {
    let session = shelfmark.Session.openAt(std.string(appinfoPath), std.string(""))
    return session.waitForSteamToQuit(timeoutMs, quietMs)
  }

  private static func state(_ s: shelfmark.OverrideState, error: String) -> EditState {
    switch s {
    case .Pending: .pending
    case .Active: .active
    case .Overwritten: .overwritten
    case .MissingApp: .missingApp
    default: .error(error)
    }
  }

  private static func original(_ o: shelfmark.Original) -> String?? {
    o.recorded ? .some(Optional(fromCxx: o.value).map(String.init)) : nil
  }

  private static func check(_ status: shelfmark.Status) throws {
    if status.ok() { return }
    let message = String(status.message)
    switch status.code {
    case .SteamRunning: throw ShelfmarkError.steamRunning(message)
    case .Busy: throw ShelfmarkError.busy(message)
    default: throw ShelfmarkError.failed(code: Int(status.code.rawValue), message: message)
    }
  }
}
