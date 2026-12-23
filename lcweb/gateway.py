#!/usr/bin/env python3
"""Web gateway for the "Web" browser on the Macintosh LC: live version.

A real browser engine (full Chromium running without a window, its own profile in ./profile)
runs here and does the JavaScript, the TLS and the layout. The LC keeps ONE connection open.
Chromium tells the gateway each time the page's picture changes (screencast); the gateway
compares it with what the LC already shows and sends only the rectangles that differ, so a
blinking cursor costs a few bytes and nothing is sent while nothing moves.

LC to gateway, one line each (MacRoman, ends with a line feed):

    HELLO <width> <height>      start, or start again: the gateway forgets what the LC shows
    GO <address or search words> | CLICK x y | KEY <characters> | BACK | FORWARD | RELOAD
    STOP | ZOOM +1 or -1 | SCROLLTO y
    SCROLL dy                   the LC has ALREADY moved its picture by dy rows
    CENTER                      the LC has put the shown screen back in the middle of its buffer
    ACK <frame number>          the frame is on the screen: the next one may come

Gateway to LC, two kinds of message:

    'W' 'F', frame number (32-bit), scroll position, page height (32-bit), flags (8-bit:
    1 = still loading, 2 = a text field has the focus, 4 = the rectangles are whole rows that
    follow one another, 8 = blank the rows read ahead), SCROLL lines taken into account so far
    (16-bit), number of rectangles (16-bit), unpacked length, packed length (32-bit); then
    for each rectangle x, y, width, height (16-bit each; y is signed and counts from the top
    of the window, as the LC also holds a screen above and a screen below it, which the
    gateway fills while the page is at rest); then the rectangles' pixels, one
    after the other, as one LZ4 block (8-bit, Macintosh system colours).

    'W' 'T', address length, title length (8-bit each), address, title (MacRoman).

At most two frames are in flight at a time: while the LC is busy the page keeps changing here
and the next frame carries the latest state, never a backlog. A large change is cut into
pieces, top first, so the page appears as it arrives. Positions are in picture pixels; at
a zoom below 1 the page is laid out wider and the picture is reduced. Only the addresses in
ALLOWED may connect.
"""
import base64
import io
import os
import select
import socket
import struct
import sys
import threading
import time
import urllib.parse

import lz4.block
import numpy
from PIL import Image, ImageFilter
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
<p style="color:#666;font-size:12px">Pages are rendered on another computer and shown here as pictures.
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

def mac_text(text, limit):
    for a, b in (("’", "'"), ("—", "-"), ("–", "-"), (" ", " ")):
        text = text.replace(a, b)
    return text.encode("mac_roman", errors="replace")[:limit]


DEBUG = bool(os.environ.get("LC_DEBUG"))     # log how long the LC takes to show each frame
DITHER = True                      # dither pictures (not text) for smoother photos

# 4 x 4 ordered-dither thresholds, as offsets of at most half a colour step (51) each way.
BAYER = (numpy.array([[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]]) / 16.0 - 0.47) * 51

ZOOMS = [0.5, 0.6, 0.75, 1.0]      # picture pixels per page pixel


INFO_JS = """([wantPictures]) => {
  const a = document.activeElement;
  const editing = !!a && (a.isContentEditable || /^(INPUT|TEXTAREA|SELECT)$/.test(a.tagName));
  const out = [window.scrollY, document.documentElement.scrollHeight, window.innerHeight,
               document.readyState, editing, document.title, null];
  if (wantPictures) {
    const top = window.scrollY, bottom = top + window.innerHeight, rects = [];
    const add = el => {
      const r = el.getBoundingClientRect();
      if (r.width < 24 || r.height < 24 || r.bottom <= 0 || r.top >= window.innerHeight) return;
      rects.push([r.left, r.top, r.right, r.bottom]);
    };
    document.querySelectorAll('img, video, canvas, picture').forEach(add);
    let n = 0;
    for (const el of document.querySelectorAll('div, section, a, span, figure, header, li')) {
      if (++n > 3000) break;
      const r = el.getBoundingClientRect();
      if (r.width < 24 || r.height < 24 || r.bottom <= 0 || r.top >= window.innerHeight) continue;
      if (getComputedStyle(el).backgroundImage.includes('url(')) add(el);
    }
    out[6] = rects.slice(0, 200);
  }
  return out;
}"""

SHARPEN = ImageFilter.UnsharpMask(radius=1, percent=140, threshold=2)
BAND = 24                      # changed rows are grouped into bands of at most this height
PIECE = 36000                  # a large change is sent in pieces of about this many pixels, top first,
                               # so that the page appears as it arrives instead of all at the end
WINDOW = 2                     # frames that may be on their way at once
IDLE_AFTER = 4.0               # seconds without a change before the screencast is paused
IDLE_CHECK = 1.0               # then one look at the page this often
FPS = 15                       # pictures taken from the page per second, at most
UNLOAD_AFTER = 120             # seconds without an LC before the page is replaced by the start page


class Client:
    """The LC's connection: what it shows, and what is on its way."""

    def __init__(self, sock, peer):
        self.sock, self.peer = sock, peer
        self.inbuf, self.out = b"", bytearray()
        self.w = self.h = 0
        self.model = None           # int16 per pixel: what the LC holds, -1 = unknown. Three screens:
        self.view = 0               # the rows from `view` are shown, the others are read ahead
        self.clear = False          # the LC is to blank its read-ahead rows (a new page)
        self.url = None
        self.waiting = []           # numbers of the frames not yet acknowledged
        self.sent_at = 0.0
        self.scrolls = 0            # SCROLL lines taken into account
        self.meta = None            # (scroll, height, flags) last sent
        self.text = None            # (url, title) last sent
        self.frames = self.bytes = self.last_size = 0

    def reset(self):
        self.model = numpy.full((3 * self.h, self.w), -1, dtype=numpy.int16)
        self.view = self.h
        self.meta = self.text = self.url = None
        self.waiting = []

    def scroll(self, dy, centre=False):
        """The LC's own rule (set_view in web.c): the shown part moves inside the buffer; when
        it would leave it, or on CENTER, the contents move so that it is in the middle again."""
        h, m = self.h, self.model
        view = self.view + dy
        if centre or view < 0 or view > 2 * h:
            d = view - h
            if abs(d) >= 3 * h:
                m[:] = -1
            elif d > 0:
                m[:-d] = m[d:]
                m[-d:] = -1
            elif d < 0:
                m[-d:] = m[:d]
                m[:-d] = -1
            view = h
        self.view = view
        self.scrolls = (self.scrolls + 1) & 0xFFFF

    def forget_ahead(self):
        self.model[:self.view] = -1
        self.model[self.view + self.h:] = -1
        self.clear = True


class Browser:
    def __init__(self):
        self.size = (494, 317)
        self.counter = 0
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
            viewport=self.viewport(), device_scale_factor=1)
        self.context.set_default_timeout(15000)
        self.page = None
        self.cdp = None
        self.casting = False
        self.raw = None             # newest screencast picture (base64 PNG) and its scroll offset
        self.raw_scroll = 0.0
        self.raw_new = False
        self.used = None            # the picture last turned into pixels
        self.cur = None             # ... and those pixels, uint8 (h, w)
        self.cur_info = None
        self.cur_scroll = 0.0
        self.changed_at = time.time()
        self.checked_at = 0.0
        self.expect_scroll = None   # (css offset, until): pictures taken before a scroll are skipped
        self.pictures = []
        self.pictures_at = 0.0
        self.ahead = None           # (first page row, pixels): rows read ahead, on their way to the LC
        self.ahead_at = 0.0
        self.capturing = False
        self.unacked = None
        self.acked_at = 0.0
        self.left_at = None         # since when no LC is connected
        self.adopt(self.context.pages[0] if self.context.pages else self.context.new_page())
        self.context.on("page", self.adopt)
        self.page.set_content(START_PAGE)

    def viewport(self):
        return {"width": round(self.size[0] / self.zoom), "height": round(self.size[1] / self.zoom)}

    # ----- the page and its screencast -----

    def adopt(self, page):
        """Links that open a new tab simply become the page shown."""
        page.on("dialog", lambda d: d.accept())
        page.on("close", lambda p: self.on_close(p))
        page.on("crash", lambda p: self.on_close(p))
        self.stop_cast()
        self.page = page
        self.cdp = self.context.new_cdp_session(page)
        self.cdp.on("Page.screencastFrame", self.on_frame)
        self.wake()

    def on_close(self, page):
        if page is self.page:
            rest = [p for p in self.context.pages if p is not page]
            self.adopt(rest[-1] if rest else self.context.new_page())

    def on_frame(self, ev):
        if not self.capturing:          # while a strip is being read ahead the page may show a passing state
            self.raw = ev["data"]
            self.raw_scroll = ev["metadata"].get("scrollOffsetY", 0)
            self.raw_new = True
        # Chromium sends the next picture only once this one is acknowledged. That is done
        # from tick(), at most FPS times a second: an animated page then costs the server a
        # bounded amount of work instead of 60 pictures a second.
        self.unacked = ev["sessionId"]

    def start_cast(self):
        if not self.casting:
            try:
                # Full-size pictures, reduced here: the rows read ahead are reduced the very
                # same way, and so match what the page shows once it has scrolled there.
                self.cdp.send("Page.startScreencast", {"format": "png", "everyNthFrame": 1})
                self.casting = True
            except PlaywrightError as e:
                log("screencast failed:", str(e).split("\n")[0][:120])

    def stop_cast(self):
        self.unacked = None
        if self.casting:
            self.casting = False
            try:
                self.cdp.send("Page.stopScreencast")
            except PlaywrightError:
                pass

    def wake(self):
        """Something happened, or may have: watch the page closely for a while."""
        self.changed_at = time.time()
        self.start_cast()

    def resize(self, w, h):
        self.size = (w, h)
        if self.page.viewport_size != self.viewport():
            self.stop_cast()
            self.page.set_viewport_size(self.viewport())
            self.cur = self.used = self.raw = None
            self.ahead = None
        self.wake()

    def tick(self, connected):
        """Called all the time: lets the engine's messages through and paces the screencast."""
        now = time.time()
        if self.unacked is not None and now - self.acked_at >= 1.0 / FPS:
            session, self.unacked, self.acked_at = self.unacked, None, now
            try:
                self.cdp.send("Page.screencastFrameAck", {"sessionId": session})
            except PlaywrightError:
                pass
        if connected:
            self.left_at = None
        elif self.left_at is None:
            self.left_at = now
        elif self.left_at and now - self.left_at > UNLOAD_AFTER:
            # Nobody is looking: put the start page back, so that the page left open
            # (scripts, video, timers) stops using the server.
            self.left_at = 0
            try:
                self.go("about:start")
            except PlaywrightError:
                pass
        if not connected:
            self.stop_cast()
        elif now - self.changed_at > IDLE_AFTER:
            # Nothing has moved for a while: stop the stream of identical pictures and
            # only glance at the page from time to time.
            if self.casting and now - self.checked_at > 0.3:
                self.stop_cast()
                self.checked_at = now
            elif not self.casting and now - self.checked_at > IDLE_CHECK:
                self.start_cast()
                self.checked_at = now
        else:
            self.start_cast()
        # How long to let the engine's messages through before the next round: short while
        # the page is being watched, longer when it is at rest or nobody is connected.
        pause = 250 if not connected else (4 if self.casting else 40)
        try:
            self.page.wait_for_timeout(pause)
        except PlaywrightError:
            time.sleep(0.05)

    # ----- commands -----

    def go(self, text):
        text = text.strip()
        if not text or text == "about:start":
            self.page.goto("about:blank")      # so that the address bar empties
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
            # Come back as soon as the answer starts arriving: the page then draws itself
            # on the LC as it loads.
            self.page.goto(url, wait_until="commit", timeout=20000)
        except PlaywrightError as e:
            reason = str(e).split("\n")[0][:200].replace("<", "&lt;")
            self.page.set_content("<html><body style='font-family:Helvetica;margin:24px'>"
                                  "<h3>This page could not be opened</h3><p>%s</p><p>%s</p></body></html>"
                                  % (url.replace("<", "&lt;"), reason))

    def keys(self, text):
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

    def command(self, client, name, arg):
        z = self.zoom
        if name == "GO":
            self.go(arg)
        elif name == "CLICK":
            x, y = (int(v) for v in arg.split()[:2])
            self.page.mouse.click(round(x / z), round(y / z))
        elif name == "KEY":
            self.keys(arg)
        elif name == "SCROLL":
            dy = int(arg)
            # The LC has moved its picture already: move ours the same way, so that only
            # the rows that came into view are sent.
            client.scroll(dy)
            now_at = self.page.evaluate("d => { window.scrollBy({top: d, behavior: 'instant'}); return window.scrollY; }", dy / z)
            self.expect_scroll = (now_at, time.time() + 0.6)
        elif name == "CENTER":
            client.scroll(0, centre=True)
            return
        elif name == "SCROLLTO":
            self.page.evaluate("y => window.scrollTo({top: y, behavior: 'instant'})", int(arg) / z)
        elif name == "STOP":
            self.page.evaluate("window.stop()")
        elif name == "BACK":
            self.page.go_back(wait_until="commit")
        elif name == "FORWARD":
            self.page.go_forward(wait_until="commit")
        elif name == "RELOAD":
            self.page.reload(wait_until="commit")
        elif name == "ZOOM":
            i = max(0, min(len(ZOOMS) - 1, ZOOMS.index(self.zoom) + (1 if int(arg) > 0 else -1)))
            self.zoom = ZOOMS[i]
            try:
                open(os.path.join(DATA, "zoom.txt"), "w").write(str(self.zoom))
            except OSError:
                pass
            self.resize(*self.size)
            client.model[:] = -1
            client.clear = True
        if name in ("GO", "RELOAD", "BACK", "FORWARD"):
            client.forget_ahead()
            self.ahead = None
        self.wake()

    # ----- pictures -----

    def info(self):
        want = True                 # the pictures' places change with every scroll
        try:
            v = self.page.evaluate(INFO_JS, [want])
        except PlaywrightError:
            return None
        if want and v[6] is not None:
            self.pictures, self.pictures_at = v[6], time.time()
        return v

    def pixels(self, raw, w, h, first_row, above=0.0):
        """A picture as h x w indexed pixels. `first_row` is its first row counted from the top
        of the page, `above` how far (page pixels) it starts above the window. Pictures are
        dithered, text is not; the dither pattern is fixed to the page, so scrolled rows
        keep the same dots."""
        img = Image.open(io.BytesIO(base64.b64decode(raw))).convert("RGB")
        if img.size != (w, h):
            img = img.resize((w, h), Image.Resampling.LANCZOS)
        # A light sharpening before the colours are reduced: the reduced page's soft text edges
        # turn into firmer strokes, for about 2% more data.
        img = img.filter(SHARPEN)
        z = self.zoom
        if DITHER and self.pictures:
            mask = numpy.zeros((h, w), dtype=bool)
            for left, t, right, b in self.pictures:
                x0, x1 = max(0, int(left * z)), min(w, int(right * z) + 1)
                y0, y1 = max(0, int((t + above) * z)), min(h, int((b + above) * z) + 1)
                if x1 > x0 and y1 > y0:
                    mask[y0:y1, x0:x1] = True
            if mask.any():
                phase = first_row % 4
                tile = numpy.tile(BAYER, (h // 4 + 2, w // 4 + 1))[phase:phase + h, :w]
                px = numpy.asarray(img, dtype=numpy.float32) + (tile * mask)[:, :, None]
                img = Image.fromarray(numpy.clip(px, 0, 255).astype(numpy.uint8), "RGB")
        data = img.quantize(palette=PALETTE, dither=Image.Dither.NONE).tobytes().translate(GRAYS)
        return numpy.frombuffer(data, dtype=numpy.uint8).reshape(h, w)

    def refresh(self, w, h):
        """Turns the newest screencast picture into pixels. True if there is something to compare."""
        if self.raw_new:
            self.raw_new = False
            if self.raw is not self.used and self.raw != self.used:
                if self.expect_scroll:
                    at, until = self.expect_scroll
                    if abs(self.raw_scroll - at) > 1.5 and time.time() < until:
                        return self.cur is not None      # taken before the scroll: wait for the next
                    self.expect_scroll = None
                info = self.info()
                if info is None:
                    return self.cur is not None
                self.cur = self.pixels(self.raw, w, h, round(info[0] * self.zoom))
                self.cur_info = info
                self.cur_scroll = self.raw_scroll
                self.used = self.raw
                self.changed_at = time.time()
        return self.cur is not None and self.cur.shape == (h, w)

    def read_ahead(self, client, meta, info):
        """Rows above or below the window that the LC does not hold yet, as (first row counted
        from the top of the window, pixels); None when there is nothing to send. They are
        taken from the page without scrolling it, when the page is at rest."""
        w, h, z = client.w, client.h, self.zoom
        if self.ahead:
            return self.ahead[0] - meta[0], self.ahead[1]
        now = time.time()
        if client.waiting or info[3] != "complete" or now - self.changed_at < 0.3 or now - self.ahead_at < 0.3:
            return None
        top, page_h, view, model = meta[0], meta[1], client.view, client.model
        margin = 20                                 # page pixels around the strip, so that its edges are
        for lo, hi in ((h, 2 * h), (-h, 0)):        # reduced and sharpened like the middle. Below first.
            lo, hi = max(lo, -top, -view), min(hi, page_h - top, 3 * h - view)
            if hi <= lo:
                continue
            unknown = numpy.flatnonzero((model[view + lo:view + hi] < 0).any(axis=1))
            if unknown.size == 0:
                continue
            a = (lo + int(unknown[0])) // 3 * 3     # multiples of 3 rows: whole page pixels at every zoom
            b = -(-(lo + int(unknown[-1]) + 1) // 3) * 3
            a = max(a, -(int(info[0] * z) // 3) * 3)
            if b <= a:
                continue
            y = info[0] + a / z
            before = margin if y >= margin else 0
            self.ahead_at = now
            # Some pages react to the capture (a bar that comes and goes). What they show
            # meanwhile is not looked at, and the screencast starts afresh afterwards, so
            # that its first picture is the page as it really is.
            self.capturing = True
            self.stop_cast()
            try:
                # With a time limit: a capture caught by a page change may never be answered.
                shot = self.page.screenshot(
                    type="png", full_page=True, timeout=4000, animations="allow", caret="initial", scale="css",
                    clip={"x": 0, "y": y - before, "width": w / z, "height": (b - a) / z + before + margin})
            except PlaywrightError as e:
                log("read-ahead skipped:", str(e).split("\n")[0][:100])
                self.ahead_at = now + 2
                return None
            finally:
                self.capturing = False
                self.start_cast()
            skip = round(before * z)
            px = self.pixels(base64.b64encode(shot), w, b - a + skip + round(margin * z), top + a - skip, before - a / z)
            self.ahead = (top + a, px[skip:skip + b - a].copy())
            return a, self.ahead[1]
        return None

    def frame(self, client):
        """The next message for the LC, or None when it already holds everything."""
        w, h = client.w, client.h
        if not self.refresh(w, h):
            return None
        if self.expect_scroll and abs(self.cur_scroll - self.expect_scroll[0]) > 1.5 and time.time() < self.expect_scroll[1]:
            return None                              # the picture we hold was taken before the scroll
        cur, info = self.cur, self.cur_info
        top, height, inner, ready, editing, title = info[:6]
        z = self.zoom
        out = b""
        url = self.page.url
        if client.url is not None and url != client.url:
            client.forget_ahead()                    # another page: what was read ahead is the old one
            self.ahead = None
        client.url = url
        if url.startswith("about:"):
            url = ""
        text = (mac_text(url, 255), mac_text(title or "Web", 60))
        if text != client.text:
            client.text = text
            out += struct.pack(">2sBB", b"WT", len(text[0]), len(text[1])) + text[0] + text[1]
        meta = (round(top * z), max(round(height * z), h), (1 if ready != "complete" else 0) | (2 if editing else 0))
        model, view = client.model, client.view
        # What is on screen comes first; the rows read ahead only when the screen is right.
        src, base = cur, view
        diff = model[view:view + h] != cur
        if not diff.any():
            diff = None
            strip = self.read_ahead(client, meta, info)
            if strip:
                lo, hi = max(0, view + strip[0]), min(3 * h, view + strip[0] + len(strip[1]))
                if hi > lo:
                    src, base = strip[1][lo - view - strip[0]:hi - view - strip[0]], lo
                    diff = model[lo:hi] != src
                    if not diff.any():
                        diff = None
                if diff is None:
                    self.ahead = None                # all of it is on the LC, or it is out of reach now
        if diff is None and meta == client.meta and not client.clear:
            return out or None
        rects, parts, size = [], [], 0
        rows = numpy.flatnonzero(diff.any(axis=1)) if diff is not None else numpy.zeros(0, dtype=int)
        if rows.size:
            # Runs of changed rows, cut into bands; each band is narrowed to the columns that differ.
            breaks = numpy.flatnonzero(numpy.diff(rows) > 3)
            starts = numpy.concatenate(([rows[0]], rows[breaks + 1]))
            ends = numpy.concatenate((rows[breaks], [rows[-1]])) + 1
            for y0, y1 in zip(starts.tolist(), ends.tolist()):
                for b0 in range(y0, y1, BAND):
                    b1 = min(y1, b0 + BAND)
                    cols = numpy.flatnonzero(diff[b0:b1].any(axis=0))
                    if cols.size == 0:
                        continue
                    x0, x1 = int(cols[0]) & ~3, min(w, (int(cols[-1]) + 4) & ~3)
                    # Rows are counted from the top of the window: negative above it.
                    rects.append((x0, base + b0 - view, x1 - x0, b1 - b0))
                    parts.append(src[b0:b1, x0:x1].tobytes())
                    model[base + b0:base + b1, x0:x1] = src[b0:b1, x0:x1]
                    size += (x1 - x0) * (b1 - b0)
                    if size >= PIECE:
                        break
                if size >= PIECE:
                    break
        raw = b"".join(parts)
        packed = lz4.block.compress(raw, mode="high_compression", compression=9, store_size=False) if raw else b""
        flags = meta[2]
        if rects and all(r[0] == 0 and r[2] == w for r in rects) and \
                all(a[1] + a[3] == b[1] for a, b in zip(rects, rects[1:])):
            flags |= 4              # whole rows, one after the other: the LC unpacks them straight into place
        if client.clear:
            flags |= 8              # the LC blanks the rows it had read ahead
            client.clear = False
        self.counter += 1
        client.waiting.append(self.counter)
        client.sent_at = time.time()
        client.meta = meta
        head = struct.pack(">2sIIIBHHII", b"WF", self.counter, meta[0], meta[1], flags, client.scrolls,
                           len(rects), len(raw), len(packed))
        client.frames += 1
        client.last_size = len(packed)
        if DEBUG and rects:
            log("frame %d: %s rows %d to %d, %d bytes" % (self.counter, "screen" if src is cur else "read-ahead",
                                                      rects[0][1], rects[-1][1] + rects[-1][3], len(packed)))
        client.bytes += len(packed)
        return out + head + b"".join(struct.pack(">HhHH", *r) for r in rects) + packed


BEAT = [time.time(), "starting"]     # when the main loop last came round, and what it was doing
STALL = 90                           # seconds without a round before the gateway gives up


def watchdog():
    """A browser call that never returns would leave the gateway listening but deaf. If the
    main loop stops coming round, the process ends; whatever runs it (the container's
    start script) starts it again."""
    while True:
        time.sleep(5)
        if time.time() - BEAT[0] > STALL:
            log("stuck for %d s in: %s. Stopping so that the gateway is started again." % (STALL, BEAT[1]))
            os._exit(3)


def serve():
    listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    listener.bind(("0.0.0.0", PORT))
    listener.listen(4)
    listener.setblocking(False)
    browser = Browser()
    log("web gateway listening on port", PORT)
    client = None

    def drop(why):
        nonlocal client
        if client:
            log("closed (%s): %d frames, %d KB" % (why, client.frames, client.bytes // 1024))
            try:
                client.sock.close()
            except OSError:
                pass
        client = None

    threading.Thread(target=watchdog, daemon=True).start()
    while True:
        BEAT[0], BEAT[1] = time.time(), "waiting"
        browser.tick(client is not None)
        try:
            sock, addr = listener.accept()
        except OSError:
            sock = None
        if sock:
            if addr[0] not in ALLOWED:
                log("refused", addr[0])
                sock.close()
            else:
                drop("replaced")
                try:
                    sock.setblocking(False)
                    sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
                    client = Client(sock, addr[0])
                    log("connected", addr[0])
                except OSError:                 # gone again already
                    sock.close()
        if not client:
            continue
        try:
            readable, writable, _ = select.select([client.sock], [client.sock] if client.out else [], [], 0)
            if readable:
                data = client.sock.recv(4096)
                if not data:
                    drop("by the LC")
                    continue
                client.inbuf += data
                if len(client.inbuf) > 8192 and b"\n" not in client.inbuf:
                    drop("line too long")
                    continue
            while b"\n" in client.inbuf:
                line, client.inbuf = client.inbuf.split(b"\n", 1)
                name, _, arg = line.decode("mac_roman").partition(" ")
                if name == "ACK":
                    seq, _, ticks = arg.strip().partition(" ")
                    if client.waiting and seq == str(client.waiting[0]):
                        client.waiting.pop(0)
                        if DEBUG:
                            log("frame %s shown in %.0f ms (%d bytes; LC ticks receive/unpack/draw: %s)"
                                % (seq, (time.time() - client.sent_at) * 1000, client.last_size, ticks))
                elif name == "HELLO":
                    w, h = (int(v) for v in arg.split()[:2])
                    # Multiples of 12 and 3: the page is then reduced by an exact ratio at every
                    # zoom, and rows scrolled by a multiple of 3 come out identical.
                    client.w, client.h = max(72, min(504, w)) // 12 * 12, max(63, min(342, h)) // 3 * 3
                    client.reset()
                    browser.resize(client.w, client.h)
                elif client.w:
                    started = time.time()
                    BEAT[1] = "command " + name
                    try:
                        browser.command(client, name, arg)
                    except Exception as e:
                        log("command failed:", name, str(e).split("\n")[0][:160])
                    shown = arg if name != "KEY" else "(%d keys)" % len(arg)
                    log("%s %s  %.0f ms" % (name, shown[:80], (time.time() - started) * 1000))
                    client.sent_at += time.time() - started      # the LC's answers waited meanwhile
            if client.waiting and time.time() - client.sent_at > 20:
                drop("no acknowledgement")
                continue
            if client.w and len(client.waiting) < WINDOW and len(client.out) < 2000:
                BEAT[1] = "making a frame"
                try:
                    msg = browser.frame(client)
                except Exception as e:
                    log("frame failed:", str(e).split("\n")[0][:160])
                    msg = None
                if msg:
                    client.out += msg
            if client.out:
                try:
                    n = client.sock.send(client.out[:65536])
                    del client.out[:n]
                except BlockingIOError:
                    pass
        except Exception as e:      # whatever goes wrong with one connection, the gateway stays up
            drop(str(e).split("\n")[0][:60])


if __name__ == "__main__":
    serve()
