// SPDX-License-Identifier: GPL-3.0-or-later
// Draws the README's header: "Shelfmark" on the left, the app icon on the
// right, the text's ink centred on the icon. Transparent background, so it
// comes in two text colours, for GitHub's light and dark themes.
//
//   swift macos/icon/draw_icon.swift icon.png
//   swift macos/icon/draw_wordmark.swift icon.png docs/images/wordmark-light.png light
//   swift macos/icon/draw_wordmark.swift icon.png docs/images/wordmark-dark.png dark
import AppKit
import CoreText

let args = CommandLine.arguments
guard args.count == 4, let icon = NSImage(contentsOfFile: args[1]), args[3] == "light" || args[3] == "dark" else {
  FileHandle.standardError.write(Data("usage: draw_wordmark.swift <icon.png> <out.png> light|dark\n".utf8))
  exit(2)
}
// GitHub's text colours (light theme: #1f2328, dark theme: #f0f6fc).
let textColor =
  args[3] == "light"
  ? NSColor(srgbRed: 0x1f / 255, green: 0x23 / 255, blue: 0x28 / 255, alpha: 1)
  : NSColor(srgbRed: 0xf0 / 255, green: 0xf6 / 255, blue: 0xfc / 255, alpha: 1)

// Drawn at 2x: shown 128 px high in the README.
let iconSize: CGFloat = 256
let gap: CGFloat = 28
let text = NSAttributedString(
  string: "Shelfmark",
  attributes: [.font: NSFont.systemFont(ofSize: 132, weight: .bold), .foregroundColor: textColor])
let line = CTLineCreateWithAttributedString(text)
// The ink's bounds, not the font's line height, so the letters (not the
// line box) are centred on the icon.
let ink = CTLineGetImageBounds(line, nil)

let width = Int((ink.width + gap + iconSize).rounded(.up))
let height = Int(iconSize)
let rep = NSBitmapImageRep(
  bitmapDataPlanes: nil, pixelsWide: width, pixelsHigh: height, bitsPerSample: 8, samplesPerPixel: 4,
  hasAlpha: true, isPlanar: false, colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0)!
NSGraphicsContext.saveGraphicsState()
let context = NSGraphicsContext(bitmapImageRep: rep)!
NSGraphicsContext.current = context

let cg = context.cgContext
cg.textPosition = CGPoint(x: -ink.minX, y: (iconSize - ink.height) / 2 - ink.minY)
CTLineDraw(line, cg)
icon.draw(in: NSRect(x: CGFloat(width) - iconSize, y: 0, width: iconSize, height: iconSize))

NSGraphicsContext.restoreGraphicsState()
try rep.representation(using: .png, properties: [:])!.write(to: URL(fileURLWithPath: args[2]))
