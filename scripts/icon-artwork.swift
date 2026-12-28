// Run with "swift scripts/icon-artwork.swift" from the project root to rebuild the icon.
import AppKit

let output = URL(fileURLWithPath: "assets/HosMirror.png")
let mark = NSImage(contentsOfFile: "assets/Mark.png")!
let image = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: 1024, pixelsHigh: 1024,
                            bitsPerSample: 8, samplesPerPixel: 4, hasAlpha: true,
                            isPlanar: false, colorSpaceName: .deviceRGB,
                            bytesPerRow: 0, bitsPerPixel: 0)!
let context = NSGraphicsContext(bitmapImageRep: image)!
NSGraphicsContext.saveGraphicsState()
NSGraphicsContext.current = context
context.imageInterpolation = .high
let canvas = context.cgContext
canvas.clear(CGRect(x: 0, y: 0, width: 1024, height: 1024))
canvas.saveGState()
canvas.setShadow(offset: CGSize(width: 0, height: -9), blur: 18,
                 color: CGColor(gray: 0, alpha: 0.15))
let tile = NSBezierPath(roundedRect: NSRect(x: 100, y: 100, width: 824, height: 824),
                        xRadius: 186, yRadius: 186)
NSColor.white.setFill()
tile.fill()
canvas.restoreGState()
mark.draw(in: NSRect(x: 184, y: 188, width: 656, height: 656))
NSGraphicsContext.restoreGraphicsState()
try image.representation(using: .png, properties: [:])!.write(to: output, options: .atomic)
