// swift-tools-version: 6.0
// SPDX-License-Identifier: GPL-3.0-or-later
// The macOS app's Swift side. The C++ library (src/, include/) is compiled
// here as the ShelfmarkCxx target and called through Swift's C++ interop.
// The CLI and Homebrew build use CMake instead; both build the same sources.
import PackageDescription

let cxxSources = ["src/core", "src/io", "src/overrides", "src/session"]

let package = Package(
  name: "steam-shelfmark",
  platforms: [.macOS(.v14)],
  products: [
    .library(name: "ShelfmarkKit", targets: ["ShelfmarkKit"]),
    .executable(name: "Shelfmark", targets: ["Shelfmark"]),
  ],
  targets: [
    .target(
      name: "ShelfmarkCxx",
      path: ".",
      sources: cxxSources,
      publicHeadersPath: "include",
      cxxSettings: [
        .headerSearchPath("src/core"),
        // nlohmann/json from Homebrew (Apple Silicon and Intel prefixes).
        .unsafeFlags(["-I/opt/homebrew/include", "-I/usr/local/include"]),
      ]
    ),
    .target(
      name: "ShelfmarkKit",
      dependencies: ["ShelfmarkCxx"],
      path: "macos/Sources/ShelfmarkKit",
      swiftSettings: [.interoperabilityMode(.Cxx)]
    ),
    // The app (SwiftUI). `swift run Shelfmark` starts it without an .app bundle;
    // macos/make_app.sh (later) wraps it into Shelfmark.app.
    .executableTarget(
      name: "Shelfmark",
      dependencies: ["ShelfmarkKit"],
      path: "macos/Sources/Shelfmark",
      swiftSettings: [.interoperabilityMode(.Cxx)]
    ),
    .testTarget(
      name: "ShelfmarkKitTests",
      dependencies: ["ShelfmarkKit"],
      path: "macos/Tests/ShelfmarkKitTests",
      swiftSettings: [.interoperabilityMode(.Cxx)]
    ),
  ],
  cxxLanguageStandard: .cxx20
)
