// SPDX-License-Identifier: GPL-3.0-or-later
// Draws Shelfmark's app icon: a shelf of dark navy books, one grey book
// leaning against its neighbour with a piston arm on its spine.
//
//   swift macos/icon/draw_icon.swift <out.png>     # 1024x1024 PNG
//
// macos/make_app.sh turns the PNG into AppIcon.icns.
import AppKit

func color(_ hex: UInt32, _ alpha: CGFloat = 1) -> CGColor {
  CGColor(
    srgbRed: CGFloat((hex >> 16) & 0xff) / 255, green: CGFloat((hex >> 8) & 0xff) / 255,
    blue: CGFloat(hex & 0xff) / 255, alpha: alpha)
}

struct Book {
  var pivot, width, height: CGFloat  // pivot: x of the bottom-right corner, on the shelf
  var color: UInt32
  var tilt: CGFloat = 0  // radians, clockwise: the top leans right
  var featured = false
}

let grey: UInt32 = 0xc3cad2
let navy = color(0x1b2838)
let shelfTop: CGFloat = 300

func drawPiston(_ ctx: CGContext) {
  // In the featured book's coordinates (x from -width to 0, y up from the
  // shelf): big ring upper right, small joint lower left, linked by a rod.
  let big = CGPoint(x: -58, y: 322)
  let small = CGPoint(x: -102, y: 150)
  let dx = big.x - small.x
  let dy = big.y - small.y
  let length = (dx * dx + dy * dy).squareRoot()
  let rodEnd = CGPoint(x: big.x - dx / length * 50, y: big.y - dy / length * 50)
  ctx.setStrokeColor(navy)
  ctx.setLineCap(.round)
  ctx.setLineWidth(38)
  ctx.move(to: small)
  ctx.addLine(to: rodEnd)
  ctx.strokePath()
  let circles: [(CGPoint, CGFloat, CGColor)] = [
    (big, 58, navy), (big, 37, color(grey)), (big, 22, navy),
    (small, 32, navy), (small, 12, color(grey)),
  ]
  for (center, radius, fill) in circles {
    ctx.setFillColor(fill)
    ctx.fillEllipse(in: CGRect(x: center.x - radius, y: center.y - radius, width: radius * 2, height: radius * 2))
  }
}

func drawBook(_ ctx: CGContext, _ book: Book) {
  ctx.saveGState()
  defer { ctx.restoreGState() }
  ctx.translateBy(x: book.pivot, y: shelfTop)
  ctx.rotate(by: -book.tilt)
  let w = book.width
  let h = book.height
  ctx.saveGState()
  ctx.setShadow(offset: CGSize(width: 6, height: -2), blur: 12, color: color(0x000000, 0.35))
  ctx.addPath(
    CGPath(roundedRect: CGRect(x: -w, y: 0, width: w, height: h), cornerWidth: 14, cornerHeight: 14, transform: nil))
  ctx.setFillColor(color(book.color))
  ctx.fillPath()
  ctx.restoreGState()
  // Bands near the top and bottom of the spine, and a light edge.
  ctx.setFillColor(book.featured ? color(0x000000, 0.12) : color(0xffffff, 0.10))
  ctx.fill(CGRect(x: -w, y: h - 62, width: w, height: 14))
  ctx.fill(CGRect(x: -w, y: 46, width: w, height: 14))
  ctx.setFillColor(color(0xffffff, book.featured ? 0.25 : 0.08))
  ctx.fill(CGRect(x: -w + 8, y: 10, width: 8, height: h - 20))
  if book.featured { drawPiston(ctx) }
}

func drawIcon(size: Int) -> CGImage {
  let ctx = CGContext(
    data: nil, width: size, height: size, bitsPerComponent: 8, bytesPerRow: 0,
    space: CGColorSpace(name: CGColorSpace.sRGB)!, bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
  ctx.scaleBy(x: CGFloat(size) / 1024, y: CGFloat(size) / 1024)

  // macOS icon shape: an 824-point rounded square in a 1024 canvas, with a shadow.
  let body = CGPath(
    roundedRect: CGRect(x: 100, y: 100, width: 824, height: 824), cornerWidth: 185, cornerHeight: 185,
    transform: nil)
  ctx.saveGState()
  ctx.setShadow(offset: CGSize(width: 0, height: -12), blur: 28, color: color(0x000000, 0.35))
  ctx.addPath(body)
  ctx.setFillColor(color(0x426d8e))
  ctx.fillPath()
  ctx.restoreGState()

  ctx.saveGState()
  ctx.addPath(body)
  ctx.clip()
  let background = CGGradient(
    colorsSpace: nil, colors: [color(0x5b88aa), color(0x335a78)] as CFArray, locations: [0, 1])!
  ctx.drawLinearGradient(background, start: CGPoint(x: 512, y: 924), end: CGPoint(x: 512, y: 100), options: [])
  ctx.setFillColor(color(0xffffff, 0.05))
  ctx.fill(CGRect(x: 100, y: 292, width: 824, height: 6))

  // The grey book leans right on its bottom-right corner; its top touches the
  // next book, which starts where that corner ends up.
  let tilt: CGFloat = 0.15
  let featuredPivot: CGFloat = 548
  let featuredHeight: CGFloat = 500
  let nextX = featuredPivot + featuredHeight * sin(tilt) + 2
  let books = [
    Book(pivot: 301, width: 96, height: 395, color: 0x15263a),
    Book(pivot: 391, width: 82, height: 455, color: 0x1a2e45),
    Book(pivot: featuredPivot, width: 150, height: featuredHeight, color: grey, tilt: tilt, featured: true),
    Book(pivot: nextX + 88, width: 88, height: 505, color: 0x172a40),
    Book(pivot: nextX + 186, width: 90, height: 420, color: 0x1c3149),
  ]
  for book in books { drawBook(ctx, book) }

  // The shelf, in front of the books' feet.
  ctx.saveGState()
  ctx.setShadow(offset: CGSize(width: 0, height: -10), blur: 18, color: color(0x000000, 0.45))
  ctx.addPath(
    CGPath(
      roundedRect: CGRect(x: 170, y: 252, width: 684, height: 56), cornerWidth: 12, cornerHeight: 12, transform: nil))
  ctx.setFillColor(color(0x5a3a22))
  ctx.fillPath()
  ctx.restoreGState()
  ctx.setFillColor(color(0x7a5232))
  ctx.fill(CGRect(x: 170, y: 290, width: 684, height: 18))
  ctx.setFillColor(color(0x000000, 0.12))
  ctx.fill(CGRect(x: 170, y: 252, width: 684, height: 8))
  ctx.restoreGState()
  return ctx.makeImage()!
}

guard CommandLine.arguments.count == 2 else {
  FileHandle.standardError.write(Data("usage: draw_icon.swift <out.png>\n".utf8))
  exit(2)
}
let png = NSBitmapImageRep(cgImage: drawIcon(size: 1024)).representation(using: .png, properties: [:])!
try png.write(to: URL(fileURLWithPath: CommandLine.arguments[1]))
