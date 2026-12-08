// SPDX-License-Identifier: GPL-3.0-or-later
// Shelfmark: rename games and set their sort names in Steam's library.
import AppKit
import ShelfmarkKit
import SwiftUI

@main
struct ShelfmarkApp: App {
  @NSApplicationDelegateAdaptor(AppDelegate.self) private var appDelegate
  // `-appinfo <path>` and `-overrides <path>` on the command line (read by
  // UserDefaults) point the app at a copy instead of Steam's own file.
  @State private var model = LibraryModel(
    appinfoPath: UserDefaults.standard.string(forKey: "appinfo") ?? "",
    overridesPath: UserDefaults.standard.string(forKey: "overrides") ?? "")
  @State private var watcher = SteamWatcher()

  var body: some Scene {
    Window("Shelfmark", id: "main") {
      ContentView(model: model)
        .frame(minWidth: 760, minHeight: 420)
        .task {
          model.load()
          watcher.start(model)
        }
    }
    .commands {
      CommandGroup(replacing: .newItem) {}
      CommandGroup(after: .pasteboard) {
        Divider()
        Button("Restore All Originals…") { model.requestRestoreAll() }
          .disabled(model.editedCount == 0)
      }
      CommandGroup(after: .toolbar) {
        Button("Reload") { model.refresh() }
          .keyboardShortcut("r")
      }
    }
  }
}

final class AppDelegate: NSObject, NSApplicationDelegate {
  func applicationDidFinishLaunching(_ notification: Notification) {
    // Run as a bare executable (`swift run Shelfmark`) the process isn't a
    // regular app with a Dock icon and menu bar until it says so.
    NSApp.setActivationPolicy(.regular)
    NSApp.activate()
  }

  func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { true }
}

/// Tells the model when Steam may have started or quit. Steam's client
/// process (steam_osx) is started by the Steam.app launcher, so rather than
/// trusting one bundle id, any app launching or quitting makes the model
/// look at the process list again (cheap), and a timer catches the rest.
@MainActor final class SteamWatcher {
  private var observers: [NSObjectProtocol] = []
  private var timer: Timer?

  func start(_ model: LibraryModel) {
    guard observers.isEmpty else { return }
    let check: @Sendable (Notification) -> Void = { _ in
      Task { @MainActor in await model.checkSteam() }
    }
    let workspace = NSWorkspace.shared.notificationCenter
    for name in [NSWorkspace.didLaunchApplicationNotification, NSWorkspace.didTerminateApplicationNotification] {
      observers.append(workspace.addObserver(forName: name, object: nil, queue: .main, using: check))
    }
    // Coming back to the app: Steam (or the CLI) may have changed appinfo.vdf.
    observers.append(
      NotificationCenter.default.addObserver(
        forName: NSApplication.didBecomeActiveNotification, object: nil, queue: .main
      ) { _ in
        Task { @MainActor in
          model.refresh()
          await model.checkSteam()
        }
      })
    timer = Timer.scheduledTimer(withTimeInterval: 5, repeats: true) { _ in
      Task { @MainActor in await model.checkSteam() }
    }
  }
}
