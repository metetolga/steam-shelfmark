// SPDX-License-Identifier: GPL-3.0-or-later
// Draws the GitHub social preview (1280x640): the app icon next to the name
// and a one-line description. Upload it in the repo's Settings > General >
// Social preview (GitHub has no API for it).
//
//   swift macos/icon/draw_icon.swift icon.png
//   swift macos/icon/draw_social_preview.swift icon.png docs/images/social-preview.png
import AppKit

guard CommandLine.arguments.count == 3, let icon = NSImage(contentsOfFile: CommandLine.arguments[1]) else {
  FileHandle.standardError.write(Data("usage: draw_social_preview.swift <icon.png> <out.png>\n".utf8))
  exit(2)
}
let width = 1280
let height = 640
let rep = NSBitmapImageRep(
  bitmapDataPlanes: nil, pixelsWide: width, pixelsHigh: height, bitsPerSample: 8, samplesPerPixel: 4,
  hasAlpha: true, isPlanar: false, colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0)!
NSGraphicsContext.saveGraphicsState()
NSGraphicsContext.current = NSGraphicsContext(bitmapImageRep: rep)

// The icon's background colours, darker so the icon stands out.
NSGradient(
  starting: NSColor(srgbRed: 0x2c / 255, green: 0x4c / 255, blue: 0x68 / 255, alpha: 1),
  ending: NSColor(srgbRed: 0x14 / 255, green: 0x24 / 255, blue: 0x36 / 255, alpha: 1))!
  .draw(in: NSRect(x: 0, y: 0, width: width, height: height), angle: -90)

icon.draw(in: NSRect(x: 70, y: 120, width: 400, height: 400))

let title: [NSAttributedString.Key: Any] = [
  .font: NSFont.systemFont(ofSize: 96, weight: .bold), .foregroundColor: NSColor.white,
]
let subtitle: [NSAttributedString.Key: Any] = [
  .font: NSFont.systemFont(ofSize: 38, weight: .regular),
  .foregroundColor: NSColor(white: 1, alpha: 0.82),
]
let note: [NSAttributedString.Key: Any] = [
  .font: NSFont.systemFont(ofSize: 26, weight: .medium),
  .foregroundColor: NSColor(white: 1, alpha: 0.55),
]
NSAttributedString(string: "Shelfmark", attributes: title).draw(at: NSPoint(x: 520, y: 360))
NSAttributedString(
  string: "Rename games and set their sort order\nin your Steam library on macOS.", attributes: subtitle
)
.draw(in: NSRect(x: 524, y: 200, width: 720, height: 140))
NSAttributedString(string: "Free and open source · steam-shelfmark", attributes: note)
  .draw(at: NSPoint(x: 526, y: 140))

NSGraphicsContext.restoreGraphicsState()
try rep.representation(using: .png, properties: [:])!.write(to: URL(fileURLWithPath: CommandLine.arguments[2]))
