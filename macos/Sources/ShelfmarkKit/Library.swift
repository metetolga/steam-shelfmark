// SPDX-License-Identifier: GPL-3.0-or-later
// Swift side of the library: wraps shelfmark::Session (C++) in Swift types.
import CxxStdlib
import ShelfmarkCxx

public struct Game: Identifiable, Equatable, Sendable {
  public let id: UInt32
  public let name: String
  public let sortAs: String?
  public let type: String
  /// A game or demo; everything else in appinfo.vdf (tools, configs, DLC) is not.
  public let isGame: Bool
  public let hasSavedEdit: Bool
}

public enum ShelfmarkError: Error, Equatable {
  case failed(code: Int, message: String)
}

public struct Library {
  private var session: shelfmark.Session

  /// Opens Steam's appinfo.vdf (or `appinfoPath`) and the saved edits (or `overridesPath`).
  public init(appinfoPath: String = "", overridesPath: String = "") throws {
    session = shelfmark.Session.openAt(std.string(appinfoPath), std.string(overridesPath))
    try Library.check(session.status())
  }

  public func games() -> [Game] {
    session.games().map { row in
      Game(id: row.appId, name: String(row.name), sortAs: Optional(fromCxx: row.sortas).map(String.init),
           type: String(row.type), isGame: row.isGame, hasSavedEdit: row.hasSavedEdit)
    }
  }

  public mutating func setName(_ name: String, for appId: UInt32) throws {
    let result = session.setField(appId, .Name, std.string(name), .Apply)
    try Library.check(result.status)
  }

  private static func check(_ status: shelfmark.Status) throws {
    if !status.ok() {
      throw ShelfmarkError.failed(code: Int(status.code.rawValue), message: String(status.message))
    }
  }
}
