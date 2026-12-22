#!/usr/bin/env python3
"""Web gateway for the "Web" browser on the Macintosh LC.

A real browser engine (full Chromium running without a window, its own profile in ./profile) runs here and
does the JavaScript, the TLS and the layout. The LC sends one command per connection:

    <width> <height> <number of the last complete frame it holds> <COMMAND> [arguments]\\n

and gets back one frame: the visible part of the page as an 8-bit picture in the
Macintosh system colours; only the rows that changed are sent, as one LZ4 block.

    'W' 'E', width, height (16-bit), scroll position, page height (32-bit),
    url length, title length (16-bit), rows to move the old picture by (16-bit, signed),
    frame number (32-bit), flags (8-bit: 1 = come back for more, 2 = a text field has the focus), packed length (32-bit), url, title (MacRoman), then one
    byte per row (1 = changed), then the changed rows together as one LZ4 block.

Commands: GO <url or search words>, CLICK x y, TYPE <text>, SCROLL dy, SCROLLTO y,
BACK, FORWARD, RELOAD, ZOOM +1 or -1, FRAME, and PEEK dy (the screen dy further down,
fetched ahead without scrolling; frame number 0 means there is none). Positions are in picture pixels; at a zoom
below 1 the page is laid out wider and the picture is reduced. Only the addresses in ALLOWED may connect.
"""
import base64
import io
import os
import re
import socketserver
import struct
import sys
import time
import urllib.parse

import lz4.block
import numpy
from PIL import Image
from playwright.sync_api import Error as PlaywrightError
from playwright.sync_api import sync_playwright

PORT = 6802
ALLOWED = set(os.environ.get("LC_ALLOWED", "10.0.0.240,127.0.0.1").split(","))
HERE = os.path.dirname(os.path.abspath(__file__))
DATA = os.environ.get("LC_DATA", HERE)          # browser profile and zoom setting (set in the container)
KEYS = {"\r": "Enter", "\x03": "Enter", "\x08": "Backspace", "\t": "Tab", "\x1b": "Escape",
        "\x1c": "ArrowLeft", "\x1d": "ArrowRight", "\x1e": "ArrowUp", "\x1f": "ArrowDown",
        "\x7f": "Delete"}
START_PAGE = """<html><body style="font-family:Helvetica,Arial;margin:24px;background:#eee">
<h2>Web for Macintosh LC</h2>
<p>Type an address or search words in the bar above and press Return.</p>
<p style="line-height:2em;font-size:18px">
<a href="https://www.google.com">Google</a><br>
<a href="https://duckduckgo.com">DuckDuckGo</a><br>
<a href="https://en.wikipedia.org">Wikipedia</a><br>
<a href="https://news.ycombinator.com">Hacker News</a><br>
<a href="https://lite.cnn.com">CNN Lite</a></p>
<p style="color:#666;font-size:12px">Pages are rendered on the MacBook and shown here as pictures.
Command-L: address. Command-R: reload. Command-[ and Command-]: back and forward.</p>
</body></html>"""


def log(*a):
    now = time.time()
    print(time.strftime("%H:%M:%S", time.localtime(now)) + ".%03d" % (now % 1 * 1000), *a, flush=True)


def mac_palette():
    """The standard Macintosh 8-bit system colours, as a flat RGB list."""
    lv = [255, 204, 153, 102, 51, 0]
    pal = [(r, g, b) for r in lv for g in lv for b in lv][:215]
    ramp = [0xEE, 0xDD, 0xBB, 0xAA, 0x88, 0x77, 0x55, 0x44, 0x22, 0x11]
    pal += [(v, 0, 0) for v in ramp] + [(0, v, 0) for v in ramp]
    pal += [(0, 0, v) for v in ramp] + [(v, v, v) for v in ramp] + [(0, 0, 0)]
    return [c for rgb in pal for c in rgb]


PALETTE = Image.new("P", (1, 1))
PALETTE.putpalette(mac_palette())


def gray_table():
    """Folds the ten in-between grays onto the six main ones: text edges lose a little
    smoothness and frames compress about a third smaller."""
    ramp = [0xEE, 0xDD, 0xBB, 0xAA, 0x88, 0x77, 0x55, 0x44, 0x22, 0x11]
    cube = {255: 0, 204: 43, 153: 86, 102: 129, 51: 172, 0: 255}
    table = bytearray(range(256))
    for i, v in enumerate(ramp):
        table[245 + i] = cube[min(cube, key=lambda c: abs(c - v))]
    return bytes(table)


GRAYS = gray_table()

RUN = re.compile(rb"(.)\1{2,}", re.S)


def packbits(row):
    """PackBits for one row of bytes."""
    out = bytearray()

    def literal(chunk):
        for i in range(0, len(chunk), 128):
            part = chunk[i:i + 128]
            out.append(len(part) - 1)
            out.extend(part)

    pos = 0
    for m in RUN.finditer(row):
        start, end = m.span()
        literal(row[pos:start])
        n = end - start
        while n > 0:
            k = min(128, n)
            if k >= 2:
                out.append(257 - k)
                out.append(row[start])
            else:
                out.append(0)
                out.append(row[start])
            n -= k
        pos = end
    literal(row[pos:])
    return bytes(out)


def mac_text(text, limit):
    for a, b in (("’", "'"), ("—", "-"), ("–", "-"), (" ", " ")):
        text = text.replace(a, b)
    return text.encode("mac_roman", errors="replace")[:limit]


DITHER = True                      # dither pictures (not text) for smoother photos

# 4 x 4 ordered-dither thresholds, as offsets of at most half a colour step (51) each way.
BAYER = (numpy.array([[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]]) / 16.0 - 0.47) * 51

# Rectangles of pictures in the band of the page starting at `top`: images, video,
# canvases and elements with a background image.
PICTURES_JS = """([top, bottom]) => {
  const out = [], y0 = window.scrollY;
  const add = el => {
    const r = el.getBoundingClientRect();
    if (r.width < 24 || r.height < 24) return;
    const t = r.top + y0, b = r.bottom + y0;
    if (b <= top || t >= bottom) return;
    out.push([r.left, t - top, r.right, b - top]);
  };
  document.querySelectorAll('img, video, canvas, picture').forEach(add);
  let n = 0;
  for (const el of document.querySelectorAll('div, section, a, span, figure, header, li')) {
    if (++n > 4000) break;
    const r = el.getBoundingClientRect();
    if (r.width < 24 || r.height < 24) continue;
    const t = r.top + y0;
    if (t + r.height <= top || t >= bottom) continue;
    if (getComputedStyle(el).backgroundImage.includes('url(')) add(el);
  }
  return out.slice(0, 200);
}"""

ZOOMS = [0.5, 0.6, 0.75, 1.0]      # picture pixels per page pixel


class Browser:
    def __init__(self):
        self.size = (494, 320)
        self.counter = 0        # frame numbers handed out
        self.seq = 0            # number of the last frame sent
        self.last = None        # its pixels, to send only what changed next time
        self.last_scroll = 0
        self.peek = None        # (number, pixels, scroll) of the read-ahead frame
        self.cdp = {}
        self.followups = 0      # frames the LC should still come back for
        try:
            self.zoom = float(open(os.path.join(DATA, "zoom.txt")).read())
        except (OSError, ValueError):
            self.zoom = 0.75
        if self.zoom not in ZOOMS:
            self.zoom = 0.75
        self.play = sync_playwright().start()
        # Without a window the engine announces itself as "HeadlessChrome", and some
        # sites then refuse to serve their images. A person is browsing here, so it
        # announces itself as the ordinary Chrome it is.
        probe = self.play.chromium.launch(headless=True, channel="chromium")
        agent = probe.new_page().evaluate("navigator.userAgent").replace("HeadlessChrome", "Chrome")
        probe.close()
        self.context = self.play.chromium.launch_persistent_context(
            os.path.join(DATA, "profile"), headless=True, channel="chromium", locale="en-US", user_agent=agent,
            viewport={"width": self.size[0], "height": self.size[1]}, device_scale_factor=1)
        self.context.set_default_timeout(15000)
        self.page = self.context.pages[0] if self.context.pages else self.context.new_page()
        self.adopt(self.page)
        self.context.on("page", self.adopt)
        self.page.set_content(START_PAGE)

    def adopt(self, page):
        """Links that open a new tab simply become the page shown."""
        page.on("dialog", lambda d: d.accept())
        page.on("close", lambda p: self.on_close(p))
        self.peek = None
        self.page = page

    def on_close(self, page):
        if page is self.page:
            rest = [p for p in self.context.pages if p is not page]
            self.page = rest[-1] if rest else self.context.new_page()

    def settle(self, long=False):
        """Waits only until the page has something to show; the LC comes back for more."""
        try:
            self.page.wait_for_load_state("domcontentloaded", timeout=15000)
        except PlaywrightError:
            pass
        self.page.wait_for_timeout(150)
        self.followups = 3

    def go(self, text):
        text = text.strip()
        if not text or text == "about:start":
            self.page.set_content(START_PAGE)
            return
        # Only web pages: no file://, chrome:// or other schemes, which would show the
        # server's own files and settings to whoever drives the browser.
        scheme = text.split("://", 1)[0].lower() if "://" in text else ""
        if scheme and scheme not in ("http", "https"):
            text = "about:blank"
        if "://" in text or text.startswith("about:"):
            url = text
        elif " " in text or "." not in text:
            url = "https://duckduckgo.com/?q=" + urllib.parse.quote(text)
        else:
            url = "https://" + text
        try:
            self.page.goto(url, wait_until="domcontentloaded", timeout=20000)
        except PlaywrightError as e:
            reason = str(e).split("\n")[0][:200].replace("<", "&lt;")
            self.page.set_content("<html><body style='font-family:Helvetica;margin:24px'>"
                                  "<h3>This page could not be opened</h3><p>%s</p><p>%s</p></body></html>"
                                  % (url.replace("<", "&lt;"), reason))
            return
        self.settle(long=True)

    def type(self, text):
        run = ""
        for ch in text:
            if ch in KEYS:
                if run:
                    self.page.keyboard.type(run)
                    run = ""
                self.page.keyboard.press(KEYS[ch])
            elif ch >= " ":
                run += ch
        if run:
            self.page.keyboard.type(run)
        self.settle()

    def command(self, w, h, name, arg):
        self.size = (w, h)
        if name == "ZOOM":
            i = max(0, min(len(ZOOMS) - 1, ZOOMS.index(self.zoom) + (1 if int(arg) > 0 else -1)))
            self.zoom = ZOOMS[i]
            open(os.path.join(DATA, "zoom.txt"), "w").write(str(self.zoom))
        z = self.zoom
        view = {"width": round(w / z), "height": round(h / z)}
        if self.page.viewport_size != view:
            self.page.set_viewport_size(view)
            self.page.wait_for_timeout(300)
        if name == "GO":
            self.go(arg)
        elif name == "CLICK":
            x, y = (int(v) for v in arg.split()[:2])
            self.page.mouse.click(round(x / z), round(y / z))
            self.page.wait_for_timeout(120)
            self.settle()
        elif name == "TYPE":
            self.type(arg)
        elif name == "SCROLL":
            self.page.evaluate("d => window.scrollBy(0, d)", round(int(arg) / z))
            self.page.wait_for_timeout(40)
            self.followups = 1
        elif name == "SCROLLTO":
            self.page.evaluate("y => window.scrollTo(0, y)", round(int(arg) / z))
            self.page.wait_for_timeout(40)
            self.followups = 1
        elif name == "BACK":
            self.page.go_back(wait_until="domcontentloaded")
            self.settle()
        elif name == "FORWARD":
            self.page.go_forward(wait_until="domcontentloaded")
            self.settle()
        elif name == "RELOAD":
            self.page.reload(wait_until="domcontentloaded")
            self.settle(long=True)

    def capture(self, w, h, top):
        """The page area starting at CSS position `top`, as w x h indexed pixels."""
        z = self.zoom
        if self.page not in self.cdp:
            self.cdp[self.page] = self.context.new_cdp_session(self.page)
        shot = self.cdp[self.page].send("Page.captureScreenshot", {
            "format": "png", "optimizeForSpeed": True, "captureBeyondViewport": True,
            "clip": {"x": 0, "y": top, "width": w / z, "height": h / z, "scale": z}})
        img = Image.open(io.BytesIO(base64.b64decode(shot["data"]))).convert("RGB")
        if img.size != (w, h):
            img = img.resize((w, h), Image.Resampling.LANCZOS)
        if DITHER:
            img = self.dither(img, w, h, top)
        return img.quantize(palette=PALETTE, dither=Image.Dither.NONE).tobytes().translate(GRAYS)

    def dither(self, img, w, h, top):
        """Ordered dithering inside picture areas only, so text stays crisp. The pattern is
        fixed to the page, not the screen: a scrolled picture keeps the same dots, and
        rows the LC already holds still match."""
        z = self.zoom
        try:
            rects = self.page.evaluate(PICTURES_JS, [top, top + h / z])
        except PlaywrightError:
            return img
        if not rects:
            return img
        mask = numpy.zeros((h, w), dtype=bool)
        for left, t, right, b in rects:
            x0, x1 = max(0, int(left * z)), min(w, int(right * z) + 1)
            y0, y1 = max(0, int(t * z)), min(h, int(b * z) + 1)
            if x1 > x0 and y1 > y0:
                mask[y0:y1, x0:x1] = True
        phase = round(top * z) % 4
        tile = numpy.tile(BAYER, (h // 4 + 2, w // 4 + 1))[phase:phase + h, :w]
        px = numpy.asarray(img, dtype=numpy.float32)
        px = px + (tile * mask)[:, :, None]
        return Image.fromarray(numpy.clip(px, 0, 255).astype(numpy.uint8), "RGB")

    def metrics(self):
        for attempt in range(3):
            try:
                return self.page.evaluate(
                    "() => { const a = document.activeElement;"
                    " const editing = !!a && (a.isContentEditable ||"
                    " /^(INPUT|TEXTAREA|SELECT)$/.test(a.tagName));"
                    " return [window.scrollY, document.documentElement.scrollHeight,"
                    " window.innerHeight, document.readyState, editing]; }")
            except PlaywrightError:
                if attempt == 2:
                    raise
                self.settle()

    def pack(self, w, h, data, old, shift, scroll, height, number, more, url=b"", title=b""):
        flags = bytearray(h)
        rows = []
        for y in range(h):
            row = data[y * w:(y + 1) * w]
            src = y + shift
            if not (old and 0 <= src < h and old[src * w:(src + 1) * w] == row):
                flags[y] = 1
                rows.append(row)
        packed = b""
        if rows:
            packed = lz4.block.compress(b"".join(rows), mode="high_compression", compression=12,
                                        store_size=False)
        head = struct.pack(">2sHHIIHHhIBI", b"WE", w, h, scroll, max(height, h), len(url),
                           len(title), shift, number, more, len(packed))
        return head + url + title + bytes(flags) + packed, len(rows)

    def peek_frame(self, w, h, dy):
        """The screen the LC would see after scrolling by dy, fetched ahead of time. The
        page itself is not scrolled."""
        z = self.zoom
        top, height, inner, ready, editing = self.metrics()
        target = min(top + dy / z, max(0, height - inner))
        if ready != "complete" or target <= top + 1:
            self.peek = None
            return self.pack(w, h, b"", None, 0, 0, h, 0, 0)[0][:29]
        data = self.capture(w, h, target)
        self.counter += 1
        self.peek = (self.counter, data, round(target * z))
        return self.pack(w, h, data, None, 0, round(target * z), round(height * z), self.counter, 0)[0]

    def frame(self, w, h, client_seq):
        top, height, inner, ready, editing = self.metrics()
        title = self.page.title()
        data = self.capture(w, h, top)
        url = self.page.url
        if url.startswith("about:"):
            url = ""
        scroll, height = round(top * self.zoom), round(height * self.zoom)

        # Send only the rows that differ from what the LC already shows, after moving
        # its picture up or down by the amount scrolled. The LC holds either the last
        # frame or the read-ahead frame it has just swapped in.
        old, base = None, 0
        if self.last and client_seq == self.seq and len(self.last) == len(data):
            old, base = self.last, self.last_scroll
        elif self.peek and client_seq == self.peek[0] and len(self.peek[1]) == len(data):
            old, base = self.peek[1], self.peek[2]
        shift = scroll - base if old else 0
        if abs(shift) >= h:
            shift = 0
        more = (1 if (ready != "complete" or self.followups > 0) else 0) | (2 if editing else 0)
        number = self.counter + 1
        u, t = mac_text(url, 255), mac_text(title or "Web", 60)
        out, changed = self.pack(w, h, data, old, shift, scroll, height, number, more, u, t)
        if old is not None and changed == 0 and shift == 0:
            # Nothing new: keep the number the LC already has, so its read-ahead stays valid.
            number = client_seq
            out = self.pack(w, h, data, old, 0, scroll, height, number, more, u, t)[0]
        else:
            self.counter = number
        self.seq = number
        self.last, self.last_scroll = data, scroll
        if changed == 0 and ready == "complete":
            self.followups = min(self.followups, 1)
        self.followups = max(0, self.followups - 1)
        return out


class Handler(socketserver.StreamRequestHandler):
    timeout = 30

    def handle(self):
        peer = self.client_address[0]
        if peer not in ALLOWED:
            log("refused", peer)
            return
        line = self.rfile.readline(2048).decode("mac_roman").rstrip("\n")
        parts = line.split(" ", 4)
        if len(parts) < 4 or not all(v.isdigit() for v in parts[:3]):
            return
        client_seq = int(parts[2])
        del parts[2]
        w = max(64, min(512, int(parts[0]))) & ~1
        h = max(64, min(342, int(parts[1])))
        name, arg = parts[2], parts[3] if len(parts) > 3 else ""
        started = time.time()
        try:
            try:
                self.server.browser.command(w, h, name, arg)
            except (PlaywrightError, ValueError) as e:
                log("command failed:", str(e).split("\n")[0][:160])
            if name == "PEEK":
                data = self.server.browser.peek_frame(w, h, int(arg))
            else:
                data = self.server.browser.frame(w, h, client_seq)
        except PlaywrightError as e:
            log("frame failed:", str(e).split("\n")[0][:160])
            return
        shown = arg if name != "TYPE" else "(%d keys)" % len(arg)
        log("%s %s -> %d bytes in %.1fs" % (name, shown[:80], len(data), time.time() - started))
        try:
            self.wfile.write(data)
        except OSError:
            pass


class Server(socketserver.TCPServer):
    allow_reuse_address = True


if __name__ == "__main__":
    server = Server(("0.0.0.0", PORT), Handler)
    server.browser = Browser()
    log("web gateway listening on port", PORT)
    server.serve_forever()
