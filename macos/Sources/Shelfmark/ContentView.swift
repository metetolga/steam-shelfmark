// SPDX-License-Identifier: GPL-3.0-or-later
import AppKit
import ShelfmarkKit
import SwiftUI

struct ContentView: View {
  @Bindable var model: LibraryModel
  @State private var sortOrder = [KeyPathComparator(\Game.sortKey, comparator: .localizedStandard)]
  @State private var selection = Set<Game.ID>()

  var body: some View {
    Group {
      if let error = model.loadError {
        ContentUnavailableView {
          Label("Can't read Steam's library", systemImage: "exclamationmark.triangle")
        } description: {
          Text(error)
        } actions: {
          Button("Try Again") { model.load() }
        }
      } else {
        VStack(spacing: 0) {
          StatusBar(model: model)
          table
          Divider()
          footer
        }
      }
    }
    .searchable(text: $model.search, prompt: "Name or app ID")
    .toolbar {
      ToolbarItem(placement: .principal) {
        Picker("Show", selection: $model.filter) {
          ForEach(LibraryModel.Filter.allCases) { Text($0.rawValue).tag($0) }
        }
        .pickerStyle(.segmented)
        .help(
          model.knowsLibrary
            ? "Games: the games in your Steam library (a game appears once you've opened its page in Steam's library). Edited: the ones you changed."
            : "Games: every game and demo Steam has information about. Edited: the ones you changed.")
      }
      ToolbarItem {
        let targets = model.restorable(selection)
        Button("Restore Original", systemImage: "arrow.uturn.backward") { model.requestRestore(selection) }
          .disabled(targets.isEmpty)
          .help(
            targets.count > 1
              ? "Restore the originals of the \(targets.count) selected games"
              : "Restore the selected game's original name and sort-as")
      }
      ToolbarItem {
        Button("Apply Now", systemImage: "square.and.arrow.down") { model.applyNow() }
          .disabled(model.waitingCount == 0 || model.steamRunning)
          .help(
            model.steamRunning
              ? "Steam is running: edits go in automatically when it quits."
              : "Write the waiting edits into Steam's library.")
      }
    }
  }

  private var table: some View {
    Table(model.visibleGames.sorted(using: sortOrder), selection: $selection, sortOrder: $sortOrder) {
      TableColumn("Name", value: \.effectiveName, comparator: .localizedStandard) { game in
        EditableCell(value: game.effectiveName) { model.setName($0, for: game) }
      }
      .width(min: 160, ideal: 300)
      TableColumn("Sort As", value: \.sortKey, comparator: .localizedStandard) { game in
        EditableCell(value: game.effectiveSortAs ?? "") { model.setSortAs($0, for: game) }
          .help("Steam sorts the library by this instead of the name. Empty: sort by name.")
      }
      .width(min: 100, ideal: 200)
      TableColumn("Status") { game in
        StatusLabel(game: game)
      }
      .width(min: 90, ideal: 170)
      TableColumn("App ID", value: \.id) { game in
        Text(String(game.id)).monospacedDigit().foregroundStyle(.secondary)
      }
      .width(min: 60, ideal: 70, max: 110)
      TableColumn("Type", value: \.type, comparator: .localizedStandard) { game in
        Text(game.type).foregroundStyle(.secondary)
      }
      .width(min: 50, ideal: 60, max: 110)
    }
    .contextMenu(forSelectionType: Game.ID.self) { ids in
      let targets = model.restorable(ids)
      if !ids.isEmpty {
        Button(targets.count > 1 ? "Restore \(targets.count) Originals" : "Restore Original") {
          model.requestRestore(ids)
        }
        .disabled(targets.isEmpty)
      }
      if ids.count == 1, let id = ids.first {
        Button("Copy App ID") {
          NSPasteboard.general.clearContents()
          NSPasteboard.general.setString(String(id), forType: .string)
        }
      }
    }
    .confirmationDialog(
      model.restoreRequest?.title ?? "",
      isPresented: Binding(
        get: { model.restoreRequest != nil },
        set: { if !$0 { model.restoreRequest = nil } })
    ) {
      Button("Restore", role: .destructive) { model.confirmRestore() }
      Button("Cancel", role: .cancel) { model.restoreRequest = nil }
    } message: {
      Text(
        model.steamRunning
          ? "Their names and sort-as go back to what Steam had, once Steam quits."
          : "Their names and sort-as go back to what Steam had.")
    }
  }

  private var footer: some View {
    HStack {
      Text("\(model.visibleGames.count) shown · \(model.editedCount) edited")
      if model.waitingCount > 0 {
        Text("· \(model.waitingCount) waiting for Steam to quit")
      }
      Spacer()
      Text("Not affiliated with Valve or Steam.")
    }
    .font(.caption)
    .foregroundStyle(.secondary)
    .padding(.horizontal, 10)
    .padding(.vertical, 5)
  }
}

/// Steam's state and the last message, above the table.
struct StatusBar: View {
  @Bindable var model: LibraryModel

  var body: some View {
    VStack(spacing: 0) {
      if model.applyingAfterQuit {
        row {
          ProgressView().controlSize(.small)
          Text("Steam quit. Waiting for it to finish writing its library, then applying your edits…")
        }
      } else if model.steamRunning {
        row {
          Image(systemName: "info.circle").foregroundStyle(.orange)
          Text("Steam is running. Edits are saved now and go into your library when Steam quits.")
        }
      }
      if let notice = model.notice {
        row {
          switch notice {
          case .info(let text):
            Image(systemName: "checkmark.circle").foregroundStyle(.green)
            Text(text)
          case .error(let text):
            Image(systemName: "exclamationmark.triangle.fill").foregroundStyle(.red)
            Text(text).textSelection(.enabled)
          }
          Spacer()
          Button("Dismiss", systemImage: "xmark") { model.notice = nil }
            .labelStyle(.iconOnly)
            .buttonStyle(.borderless)
        }
      }
    }
  }

  private func row<Content: View>(@ViewBuilder _ content: () -> Content) -> some View {
    VStack(spacing: 0) {
      HStack(spacing: 6) {
        content()
      }
      .frame(maxWidth: .infinity, alignment: .leading)
      .font(.callout)
      .padding(.horizontal, 10)
      .padding(.vertical, 6)
      Divider()
    }
    .background(.bar)
  }
}

struct StatusLabel: View {
  let game: Game

  var body: some View {
    if let edit = game.edit {
      label(for: edit)
    }
  }

  @ViewBuilder private func label(for edit: SavedEdit) -> some View {
    if edit.restoreQueued && !edit.hasRestorableField {
      Label("Restoring when Steam quits", systemImage: "clock")
        .foregroundStyle(.orange)
        .help("Steam's original goes back when Steam quits.")
    } else {
      switch edit.state {
      case .pending:
        Label("Waiting for Steam to quit", systemImage: "clock")
          .foregroundStyle(.orange)
          .help(
            "Steam shows \"\(game.name)\" until it quits; then this edit goes in."
              + (edit.restoreQueued
                ? " The original \(edit.restoreName ? "name" : "sort-as") comes back then too." : ""))
      case .active:
        Label("Edited", systemImage: "checkmark.circle")
          .foregroundStyle(.green)
          .help(originalHelp(edit))
      case .overwritten:
        Label("Replaced by Steam", systemImage: "arrow.uturn.backward.circle")
          .foregroundStyle(.orange)
          .help("Steam replaced this edit (an update, probably). It goes back in when Steam quits, or with Apply Now.")
      case .missingApp:
        Label("Not in library", systemImage: "questionmark.circle")
          .foregroundStyle(.secondary)
      case .error(let message):
        Label("Can't apply", systemImage: "exclamationmark.triangle")
          .foregroundStyle(.red)
          .help(message)
      }
    }
  }

  private func originalHelp(_ edit: SavedEdit) -> String {
    var parts: [String] = []
    if case .some(.some(let name)) = edit.originalName { parts.append("Original name: \(name)") }
    if case .some(let sortAs) = edit.originalSortAs { parts.append("Original sort-as: \(sortAs ?? "none")") }
    return parts.isEmpty ? "Edited" : parts.joined(separator: "\n")
  }
}

/// A text field in a table cell: commits on Return or when it loses focus,
/// Escape puts the current value back.
struct EditableCell: View {
  let value: String
  let commit: (String) -> Void
  @State private var draft = ""
  @FocusState private var focused: Bool

  var body: some View {
    TextField("", text: $draft)
      .textFieldStyle(.plain)
      .focused($focused)
      .onAppear { draft = value }
      .onChange(of: value) { draft = value }
      .onSubmit(commitIfChanged)
      .onChange(of: focused) { if !focused { commitIfChanged() } }
      .onExitCommand {
        draft = value
        focused = false
      }
  }

  private func commitIfChanged() {
    let new = draft
    // Show the current value until the model has the new one: if it ignores
    // the edit (an empty name), the field shows what's really there.
    draft = value
    if new != value { commit(new) }
  }
}
