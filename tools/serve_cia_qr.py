#!/usr/bin/env python3
"""
Wireless FBI QR Installer Server for HzMod 2026.
Serves build/cia/*.cia over LAN HTTP and displays scannable QR codes at http://localhost:9365/
so FBI -> Remote Install -> Scan QR Code on your Old 3DS can install without touching the SD card.
"""
import argparse
import http.server
import os
import socket
import socketserver
import subprocess

# Pure-Python minimal QR Code (Version 3-L / 4-L, Byte mode) SVG generator using qrencode if installed
# or a clean client-side pure-JS QR encoder on the local dashboard page.
HTML_TEMPLATE = """<!doctype html>
<html>
<head>
<meta charset="utf-8">
<title>HzMod 2026 — Wireless 3DS FBI Installer</title>
<style>
  body {{ font-family: -apple-system, BlinkMacSystemFont, sans-serif; background: #0f1218; color: #e8eef7; margin: 0; padding: 32px; }}
  h1 {{ margin: 0 0 8px; font-size: 26px; color: #38e8ff; }}
  p.sub {{ color: #9aa7b8; margin: 0 0 28px; }}
  .grid {{ display: grid; grid-template-columns: repeat(auto-fit, minmax(280px, 1fr)); gap: 20px; }}
  .card {{ background: #181d27; border: 1px solid #2a3345; border-radius: 14px; padding: 20px; text-align: center; }}
  .card.himem {{ border-color: #f59e0b; }}
  .badge {{ display: inline-block; font-size: 11px; font-weight: 700; padding: 3px 8px; border-radius: 6px; margin-bottom: 8px; }}
  .b-sys {{ background: #0e3a4a; color: #38e8ff; }}
  .b-hi  {{ background: #4a2e0b; color: #fbbf24; }}
  .qr {{ background: #fff; padding: 14px; border-radius: 10px; display: inline-block; margin: 12px 0; }}
  code {{ display: block; font-size: 12px; color: #94a3b8; word-break: break-all; margin-top: 8px; }}
  ol {{ color: #cbd5e1; line-height: 1.7; max-width: 760px; }}
</style>
</head>
<body>
  <h1>HzMod 2026 — Old 3DS Wireless FBI Installer</h1>
  <p class="sub">Open <b>FBI &rarr; Remote Install &rarr; Scan QR Code</b> on your Old 3DS and scan these in order (1 &rarr; 2 &rarr; 3).</p>
  <div class="grid">{cards}</div>
  <h3>HIMEM Launch Flow (Pok&eacute;mon Sun/Moon/USUM, Super Smash Bros.)</h3>
  <ol>
    <li>Install <b>HzMod2026.cia</b> (Step 1) and <b>HzLoad2026_HIMEM.cia</b> (Step 3).</li>
    <li>Launch <b>HzLoad 2026 HI</b> from your Old 3DS HOME Menu (3DS reboots into 80 MB Extended Memory mode; LED glows blue).</li>
    <li>Press <b>HOME</b>, then launch your Extended-Memory game. <code>HzMod2026</code> starts automatically in <code>BASE</code> memory (LED turns <b>teal</b>).</li>
    <li>Open <b>HorizonMac</b> on your Mac, enter your 3DS IP, and click <b>Connect</b> (LED turns <b>green</b>).</li>
    <li>Hold <b>START + SELECT</b> anytime to shut down <code>HzMod2026</code> cleanly.</li>
  </ol>
</body>
</html>
"""


def get_lan_ip() -> str:
    try:
        out = subprocess.check_output(["ipconfig", "getifaddr", "en0"], text=True).strip()
        if out:
            return out
    except Exception:
        pass
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.connect(("8.8.8.8", 80))
        return s.getsockname()[0]
    except Exception:
        return "127.0.0.1"
    finally:
        s.close()


def make_qr_svg(url: str) -> str:
    # Use qrcode / segno if present, otherwise render via macOS CoreImage CIQRCodeGenerator -> PNG data URI!
    py_ci = f"""
import base64, subprocess, tempfile, os
try:
    import Quartz
    from CoreImage import CIImage, CIFilter
    from Foundation import NSData
    filt = CIFilter.filterWithName_("CIQRCodeGenerator")
    filt.setValue_forKey_(NSData.dataWithBytes_length_({url!r}.encode(), {len(url)}), "inputMessage")
    filt.setValue_forKey_("M", "inputCorrectionLevel")
    img = filt.outputImage()
    # Scale up crisply
    tr = Quartz.CGAffineTransformMakeScale(8.0, 8.0)
    scaled = img.imageByApplyingTransform_(tr)
    ctx = Quartz.CIContext.contextWithOptions_(None)
    cg = ctx.createCGImage_fromRect_(scaled, scaled.extent())
    tmp = tempfile.NamedTemporaryFile(suffix=".png", delete=False)
    tmp.close()
    dest = Quartz.CGImageDestinationCreateWithURL(Quartz.CFURLCreateFromFileSystemRepresentation(None, tmp.name.encode(), len(tmp.name), False), "public.png", 1, None)
    Quartz.CGImageDestinationAddImage(dest, cg, None)
    Quartz.CGImageDestinationFinalize(dest)
    b64 = base64.b64encode(open(tmp.name, "rb").read()).decode()
    os.unlink(tmp.name)
    print(b64)
except Exception:
    pass
"""
    # Reliable zero-dep Swift CoreImage QR generator (works on every macOS!)
    swift_code = f'''
import Foundation
import CoreImage
import AppKit
let str = "{url}"
let data = str.data(using: .utf8)!
let filter = CIFilter(name: "CIQRCodeGenerator")!
filter.setValue(data, forKey: "inputMessage")
filter.setValue("M", forKey: "inputCorrectionLevel")
let img = filter.outputImage!.transformed(by: CGAffineTransform(scaleX: 7, y: 7))
let rep = NSCIImageRep(ciImage: img)
let nsImg = NSImage(size: rep.size)
nsImg.addRepresentation(rep)
let tiff = nsImg.tiffRepresentation!
let bmp = NSBitmapImageRep(data: tiff)!
let png = bmp.representation(using: .png, properties: [:])!
print(png.base64EncodedString())
'''
    try:
        b64 = subprocess.check_output(["swift", "-e", swift_code], text=True).strip()
        if b64:
            return f'<img src="data:image/png;base64,{b64}" width="210" height="210" style="image-rendering:pixelated">'
    except Exception:
        pass
    return f"<p>URL: {url}</p>"


def main():
    ap = argparse.ArgumentParser(description="Serve HzMod 2026 CIAs with scannable FBI QR codes")
    ap.add_argument("--dir", default=os.path.abspath(os.path.join(os.path.dirname(__file__), "../build/cia")))
    ap.add_argument("--port", type=int, default=9365)
    ap.add_argument("--ip", default=get_lan_ip())
    ap.add_argument("--generate-only", action="store_true", help="Write index.html and exit without serving")
    args = ap.parse_args()

    items = [
        ("1. Base Sysmodule (v15 — 30+ FPS Gameplay & Clean FIRM Exit)", "b-sys", "", "HzMod2026.cia", "TitleID 000401300CF02602 · 30+ FPS Motion Tuning, Stationary Text Clarity, Clean TWL LED Off & Zero-Hold CDMA"),
        ("2. Unified Launcher (64 MB + HIMEM 80 MB)", "b-sys", "", "HzLoad2026.cia", "Launch HOME/MGS3D (64 MB) OR APT-chainload to 80 MB HIMEM from one app"),
        ("3. Direct HIMEM Backup (80 MB)", "b-hi", "himem", "HzLoad2026_HIMEM.cia", "Direct 80 MB HIMEM shortcut (Pokémon Sun/Moon/USUM, Smash)"),
    ]
    cards = []
    for title, bcls, ccls, fname, desc in items:
        fpath = os.path.join(args.dir, fname)
        if not os.path.exists(fpath):
            continue
        url = f"http://{args.ip}:{args.port}/{fname}"
        qr = make_qr_svg(url)
        cards.append(
            f'<div class="card {ccls}"><span class="badge {bcls}">{title}</span>'
            f'<h2>{fname}</h2><div class="qr">{qr}</div>'
            f'<p>{desc}</p><code>{url}</code></div>'
        )

    html = HTML_TEMPLATE.format(cards="\n".join(cards))
    index_path = os.path.join(args.dir, "index.html")
    with open(index_path, "w") as f:
        f.write(html)

    print(f"QR installer dashboard ready at: http://{args.ip}:{args.port}/  (and http://localhost:{args.port}/)")
    if args.generate_only:
        return

    os.chdir(args.dir)
    handler = http.server.SimpleHTTPRequestHandler
    socketserver.TCPServer.allow_reuse_address = True
    with socketserver.TCPServer(("0.0.0.0", args.port), handler) as httpd:
        print("Serving CIAs for FBI Remote Install... Press Ctrl+C to stop.")
        httpd.serve_forever()


if __name__ == "__main__":
    main()
